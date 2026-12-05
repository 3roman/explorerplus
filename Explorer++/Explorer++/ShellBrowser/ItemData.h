// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include "../Helper/Pidl.h"
#include "../Helper/ShellHelper.h"
#include <wil/resource.h>
#include <optional>

struct ShellBrowserItem
{
	PidlAbsolute pidlComplete;
	PidlChild pridl;
	WIN32_FIND_DATA wfd = {};
	bool isFindDataValid = false;
	std::wstring parsingName;
	std::wstring displayName;
	std::wstring editingName;
	// Drive identity is needed to remove an ejected drive from the list.
	BOOL bDrive = FALSE;
	TCHAR szDrive[4] = {};
	// Used when manually rearranging items.
	int iRelativeSort = 0;
};

bool IsRecycleBinDirectory(PCIDLIST_ABSOLUTE directory);
std::optional<ShellBrowserItem> ReadShellBrowserItem(IShellFolder *shellFolder,
	PCIDLIST_ABSOLUTE directory, PCITEMID_CHILD child, bool isRecycleBin);

struct BasicItemInfo_t
{
	BasicItemInfo_t() = default;
	BasicItemInfo_t(BasicItemInfo_t &&) = default;

	// Being able to explicitly copy this structure is important. The
	// structure can be passed to a background thread and that thread
	// needs to be able to hold its own copy of the data. A shallow copy
	// wouldn't work, as the copies would share the same underlying
	// PIDLs.
	BasicItemInfo_t(const BasicItemInfo_t &other)
	{
		pidlComplete.reset(ILCloneFull(other.pidlComplete.get()));
		pridl.reset(ILCloneChild(other.pridl.get()));
		wfd = other.wfd;
		isFindDataValid = other.isFindDataValid;
		StringCchCopy(szDisplayName, std::size(szDisplayName), other.szDisplayName);
		isRoot = other.isRoot;
	}

	unique_pidl_absolute pidlComplete;
	unique_pidl_child pridl;
	WIN32_FIND_DATA wfd;
	bool isFindDataValid;
	TCHAR szDisplayName[MAX_PATH];
	bool isRoot;

	std::wstring getFullPath() const
	{
		std::wstring fullPath;
		GetDisplayName(pidlComplete.get(), SHGDN_FORPARSING, fullPath);
		return fullPath;
	}
};
