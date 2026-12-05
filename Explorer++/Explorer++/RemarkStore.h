// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "AppController.h"
#include <boost/signals2/signal.hpp>
#include <concurrencpp/concurrencpp.h>
#include <cstdint>
#include <future>
#include <map>
#include <optional>
#include <string>
#include <vector>

class Runtime;

class RemarkStore
{
public:
	static constexpr int MAX_LENGTH = 4096;

	explicit RemarkStore(std::wstring registryKey = L"Remarks",
		std::wstring fileExtension = L".remarks.json");
	void Start(SaveLocation location, std::wstring configPath, const Runtime *runtime);
	bool IsReady() const;
	const std::wstring &Get(const std::wstring &path) const;
	void Set(const std::wstring &path, std::wstring text);
	void Rename(std::wstring oldPath, std::wstring newPath, bool directory);
	void Save(SaveLocation location, bool wait = false);

	boost::signals2::signal<void()> changed;

private:
	using Records = std::map<std::wstring, std::wstring>;
	struct RenameRequest
	{
		std::wstring oldPath;
		std::wstring newPath;
		bool directory;
	};

	static std::optional<Records> LoadRecords(SaveLocation location, const std::wstring &path,
		const std::wstring &registryKey);
	static bool SaveRecords(SaveLocation location, const std::wstring &path,
		const std::wstring &registryKey, const Records &records);
	void PollLoad(bool wait);
	void PollSave();
	bool ApplyRename(const RenameRequest &request);

	std::wstring m_path;
	const std::wstring m_registryKey;
	const std::wstring m_fileExtension;
	Records m_records;
	std::vector<RenameRequest> m_pendingRenames;
	std::future<std::optional<Records>> m_load;
	std::future<bool> m_save;
	concurrencpp::timer m_loadTimer;
	SaveLocation m_persistedLocation = SaveLocation::Registry;
	SaveLocation m_pendingLocation = SaveLocation::Registry;
	uint64_t m_revision = 0;
	uint64_t m_savedRevision = 0;
	uint64_t m_pendingRevision = 0;
	bool m_ready = false;
};
