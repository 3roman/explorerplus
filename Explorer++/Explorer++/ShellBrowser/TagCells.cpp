// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only

#include "stdafx.h"
#include "ShellBrowserImpl.h"
#include "AppServices.h"
#include "TagStore.h"
#include "../Helper/DpiCompatibility.h"

void ShellBrowserImpl::ShowTagsMenu(int row, POINT point)
{
	auto *tags = m_appServices->GetTagStore();
	if (!tags->IsReady())
	{
		return;
	}
	const auto path = GetItemByIndex(row).parsingName;
	auto definitions = tags->GetDefinitions();
	wil::unique_hmenu menu(CreatePopupMenu());
	if (!menu)
	{
		return;
	}
	if (definitions.empty())
	{
		AppendMenu(menu.get(), MF_STRING | MF_GRAYED, 1, L"No tags defined");
	}
	for (size_t i = 0; i < definitions.size(); ++i)
	{
		const auto &tag = definitions[i];
		std::wstring label;
		for (wchar_t ch : tag.name)
		{
			if (ch == L'&')
			{
				label += L'&';
			}
			label += ch;
		}
		const auto flags = MF_STRING | (tags->HasTag(path, tag.id) ? MF_CHECKED : MF_UNCHECKED);
		AppendMenu(menu.get(), flags, i + 1, label.c_str());
	}

	ClientToScreen(m_listView, &point);
	const int command = TrackPopupMenu(menu.get(), TPM_RETURNCMD | TPM_RIGHTBUTTON,
		point.x, point.y, 0, m_listView, nullptr);
	if (command > 0 && static_cast<size_t>(command) <= definitions.size())
	{
		tags->Toggle(path, definitions[command - 1].id);
		tags->Save(m_appServices->GetAppController()->GetSaveLocation());
	}
}

void ShellBrowserImpl::RefreshTags()
{
	if (!m_showFileMetadata)
	{
		return;
	}

	if (m_folderSettings.showInGroups && m_folderSettings.groupMode == SortMode::Tags)
	{
		MoveItemsIntoGroups();
	}
	if (m_folderSettings.sortMode == SortMode::Tags)
	{
		SortFolder();
	}
	if (m_folderSettings.viewMode == ViewMode::Details)
	{
		InvalidateRect(m_listView, nullptr, FALSE);
	}
}

bool ShellBrowserImpl::DrawTagCell(NMLVCUSTOMDRAW *draw)
{
	const int row = static_cast<int>(draw->nmcd.dwItemSpec);
	const auto &tags = m_appServices->GetTagStore()->GetTags(GetItemByIndex(row).parsingName);
	RECT cell{};
	if (tags.empty()
		|| !ListView_GetSubItemRect(m_listView, row, m_tagsPaintColumn, LVIR_BOUNDS, &cell))
	{
		return false;
	}

	auto background = ListView_GetBkColor(m_listView);
	if (background == CLR_NONE || cell.right - cell.left < 2 || cell.bottom - cell.top < 2)
	{
		return false;
	}
	wil::unique_hbrush backgroundBrush(CreateSolidBrush(background));
	if (!backgroundBrush)
	{
		return false;
	}

	auto dc = draw->nmcd.hdc;
	const int saved = SaveDC(dc);
	if (!saved)
	{
		return false;
	}
	// Paint over the native text, leaving the outer grid lines intact.
	RECT fill{ cell.left + 1, cell.top, cell.right - 1, cell.bottom - 1 };
	IntersectClipRect(dc, fill.left, fill.top, fill.right, fill.bottom);
	FillRect(dc, &fill, backgroundBrush.get());
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, tags.front()->color);
	auto &dpi = DpiCompatibility::GetInstance();
	const int dot = dpi.ScaleValue(m_listView, 7);
	const int gap = dpi.ScaleValue(m_listView, 5);
	const int top = cell.top + (cell.bottom - cell.top - dot) / 2;
	LONG left = cell.left + gap;
	for (const auto *tag : tags)
	{
		if (left + dot + gap >= cell.right)
		{
			break;
		}
		RECT swatch{ left, top, left + dot, top + dot };
		wil::unique_hbrush brush(CreateSolidBrush(tag->color));
		FillRect(dc, &swatch, brush.get());

		left = swatch.right + gap;
		RECT text{ left, cell.top, cell.right - gap, cell.bottom };
		DrawText(dc, tag->name.c_str(), -1, &text,
			DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
		SIZE extent{};
		GetTextExtentPoint32(dc, tag->name.c_str(), static_cast<int>(tag->name.size()), &extent);
		left += extent.cx + 2 * gap;
	}
	RestoreDC(dc, saved);
	return true;
}
