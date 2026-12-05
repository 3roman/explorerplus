// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "RemarkStore.h"
#include <boost/signals2/connection.hpp>
#include <unordered_map>

struct FileTag
{
	std::wstring id;
	std::wstring name;
	COLORREF color;
	bool operator==(const FileTag &) const = default;
};

class TagStore
{
public:
	static constexpr int MAX_TAGS = 64;
	static constexpr int MAX_NAME = 32;

	TagStore();
	bool IsReady() const;
	const std::vector<FileTag> &GetDefinitions() const;
	static std::wstring CreateId();
	void SetDefinitions(std::vector<FileTag> tags);
	bool HasTag(const std::wstring &path, const std::wstring &id) const;
	void Toggle(const std::wstring &path, const std::wstring &id);
	const std::vector<const FileTag *> &GetTags(const std::wstring &path) const;
	const std::wstring &GetText(const std::wstring &path) const;
	void Start(SaveLocation location, const std::wstring &configPath, const Runtime *runtime);
	void Save(SaveLocation location, bool wait = false);
	void Rename(const std::wstring &oldPath, const std::wstring &newPath, bool directory);

	boost::signals2::signal<void()> changed;

private:
	struct ItemLabels
	{
		std::vector<const FileTag *> tags;
		std::wstring text;
	};

	const ItemLabels &GetLabels(const std::wstring &path) const;
	void OnRecordsChanged();

	RemarkStore m_records;
	std::vector<FileTag> m_definitions;
	mutable std::unordered_map<std::wstring, ItemLabels> m_labels;
	boost::signals2::scoped_connection m_connection;
	bool m_loaded = false;
};
