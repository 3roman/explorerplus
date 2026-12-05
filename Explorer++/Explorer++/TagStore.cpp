// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only

#include "stdafx.h"
#include "TagStore.h"
#include "Storage.h"
#include "../Helper/StringHelper.h"
#include <nlohmann/json.hpp>
#include <Shlwapi.h>

namespace
{
const std::wstring DEFINITIONS_KEY = L"*Explorer++ Tag Definitions";
}

TagStore::TagStore() :
	m_records(Storage::REGISTRY_TAGS_KEY_NAME, L".tags.json"),
	m_connection(m_records.changed.connect([this] { OnRecordsChanged(); }))
{
}

void TagStore::Start(SaveLocation location, const std::wstring &configPath, const Runtime *runtime)
{
	m_records.Start(location, configPath, runtime);
}

void TagStore::Save(SaveLocation location, bool wait)
{
	m_records.Save(location, wait);
}

void TagStore::Rename(const std::wstring &oldPath, const std::wstring &newPath, bool directory)
{
	m_records.Rename(oldPath, newPath, directory);
}

bool TagStore::IsReady() const
{
	return m_records.IsReady();
}

const std::vector<FileTag> &TagStore::GetDefinitions() const
{
	return m_definitions;
}

std::wstring TagStore::CreateId()
{
	GUID guid{};
	wchar_t text[39];
	if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, text, std::size(text)))
	{
		return {};
	}
	return text;
}

void TagStore::SetDefinitions(std::vector<FileTag> tags)
{
	if (!IsReady() || tags == m_definitions)
	{
		return;
	}
	auto json = nlohmann::json::array();
	for (const auto &tag : tags)
	{
		json.push_back({ { "id", wstrToUtf8Str(tag.id) }, { "name", wstrToUtf8Str(tag.name) },
			{ "color", tag.color } });
	}
	m_definitions = std::move(tags);
	m_records.Set(DEFINITIONS_KEY, utf8StrToWstr(json.dump()));
}

const TagStore::ItemLabels &TagStore::GetLabels(const std::wstring &path) const
{
	static const ItemLabels empty;
	const auto &record = m_records.Get(path);
	if (record.empty() || m_definitions.empty())
	{
		return empty;
	}
	if (auto it = m_labels.find(path); it != m_labels.end())
	{
		return it->second;
	}

	ItemLabels labels;
	const auto json = nlohmann::json::parse(wstrToUtf8Str(record), nullptr, false);
	if (json.is_array())
	{
		for (const auto &tag : m_definitions)
		{
			if (std::find(json.begin(), json.end(), wstrToUtf8Str(tag.id)) != json.end())
			{
				labels.tags.push_back(&tag);
			}
		}
		std::sort(labels.tags.begin(), labels.tags.end(), [](const auto *lhs, const auto *rhs)
			{ return StrCmpLogicalW(lhs->name.c_str(), rhs->name.c_str()) < 0; });
		for (const auto *tag : labels.tags)
		{
			if (!labels.text.empty())
			{
				labels.text += L", ";
			}
			labels.text += tag->name;
		}
	}
	return m_labels.emplace(path, std::move(labels)).first->second;
}

bool TagStore::HasTag(const std::wstring &path, const std::wstring &id) const
{
	const auto &tags = GetTags(path);
	return std::any_of(tags.begin(), tags.end(), [&id](const auto *tag) { return tag->id == id; });
}

void TagStore::Toggle(const std::wstring &path, const std::wstring &id)
{
	if (!IsReady() || path.empty()
		|| std::none_of(m_definitions.begin(), m_definitions.end(),
			[&id](const auto &tag) { return tag.id == id; }))
	{
		return;
	}

	const bool hadTag = HasTag(path, id);
	auto json = nlohmann::json::array();
	for (const auto *tag : GetTags(path))
	{
		if (tag->id != id)
		{
			json.push_back(wstrToUtf8Str(tag->id));
		}
	}
	if (!hadTag)
	{
		json.push_back(wstrToUtf8Str(id));
	}
	m_records.Set(path, json.empty() ? std::wstring{} : utf8StrToWstr(json.dump()));
}

const std::vector<const FileTag *> &TagStore::GetTags(const std::wstring &path) const
{
	return GetLabels(path).tags;
}

const std::wstring &TagStore::GetText(const std::wstring &path) const
{
	return GetLabels(path).text;
}

void TagStore::OnRecordsChanged()
{
	if (!m_loaded)
	{
		m_loaded = true;
		const auto data = nlohmann::json::parse(wstrToUtf8Str(m_records.Get(DEFINITIONS_KEY)),
			nullptr, false);
		if (data.is_array())
		{
			for (const auto &entry : data)
			{
				if (!entry.contains("id") || !entry["id"].is_string() || !entry.contains("name")
					|| !entry["name"].is_string() || !entry.contains("color")
					|| !entry["color"].is_number_unsigned() || m_definitions.size() >= MAX_TAGS)
				{
					continue;
				}
				auto name = utf8StrToWstr(entry["name"].get_ref<const std::string &>());
				auto id = utf8StrToWstr(entry["id"].get_ref<const std::string &>());
				if (!name.empty() && name.size() <= MAX_NAME && !id.empty())
				{
					m_definitions.push_back({ std::move(id), std::move(name),
						entry["color"].get<COLORREF>() & 0x00ffffff });
				}
			}
		}
	}
	m_labels.clear();
	changed();
}
