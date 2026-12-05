// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only

#include "stdafx.h"
#include "RemarkStore.h"
#include "Runtime.h"
#include "Storage.h"
#include "../Helper/StringHelper.h"
#include <nlohmann/json.hpp>
#include <wil/registry.h>
#include <filesystem>
#include <fstream>

using namespace std::chrono_literals;

namespace
{

constexpr DWORD MAX_STORE_SIZE = 16 * 1024 * 1024;
constexpr wchar_t RECORDS_VALUE[] = L"Records";

std::wstring RegistryPath(const std::wstring &registryKey)
{
	return std::wstring(Storage::REGISTRY_APPLICATION_KEY_PATH) + L"\\"
		+ registryKey;
}

std::optional<std::string> ReadData(SaveLocation location, const std::wstring &path,
	const std::wstring &registryKey)
{
	if (location == SaveLocation::ConfigFile)
	{
		const std::filesystem::path file(path);
		std::error_code error;
		auto size = std::filesystem::file_size(file, error);
		if (error == std::errc::no_such_file_or_directory)
		{
			return std::string{};
		}
		if (error || size > MAX_STORE_SIZE)
		{
			return std::nullopt;
		}

		std::ifstream input(file, std::ios::binary);
		std::string data(static_cast<size_t>(size), '\0');
		if (!input.read(data.data(), static_cast<std::streamsize>(size)))
		{
			return std::nullopt;
		}
		return data;
	}

	const auto key = RegistryPath(registryKey);
	DWORD size = 0;
	auto result = RegGetValue(HKEY_CURRENT_USER, key.c_str(), RECORDS_VALUE, RRF_RT_REG_BINARY,
		nullptr, nullptr, &size);
	if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND)
	{
		return std::string{};
	}
	if (result != ERROR_SUCCESS || size > MAX_STORE_SIZE)
	{
		return std::nullopt;
	}

	std::string data(size, '\0');
	result = RegGetValue(HKEY_CURRENT_USER, key.c_str(), RECORDS_VALUE, RRF_RT_REG_BINARY,
		nullptr, data.data(), &size);
	if (result != ERROR_SUCCESS)
	{
		return std::nullopt;
	}
	data.resize(size);
	return data;
}

bool WriteData(SaveLocation location, const std::wstring &path, const std::wstring &registryKey,
	const std::string &data)
{
	if (data.size() > MAX_STORE_SIZE)
	{
		return false;
	}

	if (location == SaveLocation::ConfigFile)
	{
		const auto tempPath = path + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
		std::ofstream output(std::filesystem::path(tempPath), std::ios::binary | std::ios::trunc);
		output.write(data.data(), static_cast<std::streamsize>(data.size()));
		output.close();
		if (output && MoveFileEx(tempPath.c_str(), path.c_str(),
			MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			return true;
		}
		DeleteFile(tempPath.c_str());
		return false;
	}

	wil::unique_hkey key;
	if (FAILED(wil::reg::create_unique_key_nothrow(HKEY_CURRENT_USER, RegistryPath(registryKey).c_str(), key,
			wil::reg::key_access::readwrite)))
	{
		return false;
	}
	return RegSetValueEx(key.get(), RECORDS_VALUE, 0, REG_BINARY,
		reinterpret_cast<const BYTE *>(data.data()), static_cast<DWORD>(data.size())) == ERROR_SUCCESS;
}

}

RemarkStore::RemarkStore(std::wstring registryKey, std::wstring fileExtension) :
	m_registryKey(std::move(registryKey)),
	m_fileExtension(std::move(fileExtension))
{
}

void RemarkStore::Start(SaveLocation location, std::wstring configPath, const Runtime *runtime)
{
	m_persistedLocation = location;
	std::filesystem::path path(std::move(configPath));
	path.replace_extension(m_fileExtension);
	m_path = path.wstring();
	m_load = std::async(std::launch::async, &RemarkStore::LoadRecords, location, m_path,
		m_registryKey);
	m_loadTimer = runtime->GetTimerQueue()->make_timer(50ms, 50ms, runtime->GetUiThreadExecutor(),
		[this] { PollLoad(false); });
}

bool RemarkStore::IsReady() const
{
	return m_ready;
}

const std::wstring &RemarkStore::Get(const std::wstring &path) const
{
	static const std::wstring empty;
	auto it = m_records.find(path);
	return it == m_records.end() ? empty : it->second;
}

void RemarkStore::Set(const std::wstring &path, std::wstring text)
{
	if (!m_ready || path.empty() || text == Get(path))
	{
		return;
	}

	if (text.empty())
	{
		m_records.erase(path);
	}
	else
	{
		m_records.insert_or_assign(path, std::move(text));
	}
	++m_revision;
	changed();
}

void RemarkStore::Rename(std::wstring oldPath, std::wstring newPath, bool directory)
{
	if (oldPath.empty() || newPath.empty() || oldPath == newPath)
	{
		return;
	}

	RenameRequest request{ std::move(oldPath), std::move(newPath), directory };
	if (m_load.valid())
	{
		m_pendingRenames.push_back(std::move(request));
	}
	else if (m_ready && ApplyRename(request))
	{
		changed();
	}
}

bool RemarkStore::ApplyRename(const RenameRequest &request)
{
	std::vector<std::pair<std::wstring, std::wstring>> moved;
	auto item = m_records.extract(request.oldPath);
	if (item)
	{
		moved.emplace_back(request.newPath, std::move(item.mapped()));
	}

	if (request.directory)
	{
		const auto prefix = request.oldPath + L"\\";
		auto it = m_records.lower_bound(prefix);
		while (it != m_records.end() && it->first.starts_with(prefix))
		{
			const auto path = request.newPath + it->first.substr(request.oldPath.size());
			moved.emplace_back(path, std::move(it->second));
			it = m_records.erase(it);
		}
	}

	for (auto &[path, text] : moved)
	{
		m_records.insert_or_assign(std::move(path), std::move(text));
	}
	if (!moved.empty())
	{
		++m_revision;
	}
	return !moved.empty();
}

std::optional<RemarkStore::Records> RemarkStore::LoadRecords(SaveLocation location,
	const std::wstring &path, const std::wstring &registryKey)
{
	auto data = ReadData(location, path, registryKey);
	if (!data)
	{
		return std::nullopt;
	}
	Records records;
	if (data->empty())
	{
		return records;
	}

	const auto json = nlohmann::json::parse(*data, nullptr, false);
	if (!json.is_object())
	{
		return std::nullopt;
	}
	for (const auto &[key, value] : json.items())
	{
		if (!value.is_string())
		{
			return std::nullopt;
		}
		auto text = utf8StrToWstr(value.get_ref<const std::string &>());
		if (!key.empty() && !text.empty())
		{
			records.emplace(utf8StrToWstr(key), std::move(text));
		}
	}
	return records;
}

bool RemarkStore::SaveRecords(SaveLocation location, const std::wstring &path,
	const std::wstring &registryKey, const Records &records)
{
	auto json = nlohmann::json::object();
	for (const auto &[key, text] : records)
	{
		json[wstrToUtf8Str(key)] = wstrToUtf8Str(text);
	}
	return WriteData(location, path, registryKey,
		json.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
}

void RemarkStore::PollLoad(bool wait)
{
	if (!m_load.valid() || (!wait && m_load.wait_for(0ms) != std::future_status::ready))
	{
		return;
	}
	m_loadTimer.cancel();
	auto records = m_load.get();
	if (records)
	{
		m_records = std::move(*records);
		m_ready = true;
		for (const auto &request : m_pendingRenames)
		{
			ApplyRename(request);
		}
		changed();
	}
	m_pendingRenames.clear();
}

void RemarkStore::PollSave()
{
	if (m_save.get())
	{
		m_savedRevision = m_pendingRevision;
		m_persistedLocation = m_pendingLocation;
	}
}

void RemarkStore::Save(SaveLocation location, bool wait)
{
	PollLoad(wait);
	if (!m_ready)
	{
		return;
	}
	if (m_save.valid())
	{
		if (!wait && m_save.wait_for(0ms) != std::future_status::ready)
		{
			return;
		}
		PollSave();
	}
	if (m_savedRevision == m_revision && m_persistedLocation == location)
	{
		return;
	}

	m_pendingRevision = m_revision;
	m_pendingLocation = location;
	m_save = std::async(std::launch::async, &RemarkStore::SaveRecords, location, m_path,
		m_registryKey, m_records);
	if (wait)
	{
		PollSave();
	}
}
