// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only

#include "stdafx.h"
#include "ShellBrowserImpl.h"
#include "AppServices.h"
#include "RemarkStore.h"
#include "../Helper/WindowHelper.h"

namespace
{
constexpr wchar_t REMARK_EDITOR_PROPERTY[] = L"Explorer++ Remark Editor";
constexpr UINT_PTR REMARK_EDITOR_SUBCLASS_ID = 1;
}

bool ShellBrowserImpl::IsRemarkEditor(HWND window)
{
	return GetProp(window, REMARK_EDITOR_PROPERTY) != nullptr;
}

int ShellBrowserImpl::HitTestDetailsColumn(const POINT &point, ColumnType type) const
{
	if (m_folderSettings.viewMode != ViewMode::Details)
	{
		return -1;
	}
	auto column = GetColumnIndexByType(type);
	if (!column)
	{
		return -1;
	}

	LVHITTESTINFO hit = {};
	hit.pt = point;
	int row = ListView_SubItemHitTest(m_listView, &hit);
	return hit.iSubItem == *column ? row : -1;
}

void ShellBrowserImpl::BeginRemarkEdit(int row)
{
	auto *remarks = m_appServices->GetRemarkStore();
	auto column = GetColumnIndexByType(ColumnType::Remark);
	if (!remarks->IsReady() || !column)
	{
		return;
	}

	const auto path = GetItemByIndex(row).parsingName;
	if (path.empty())
	{
		return;
	}
	FinishRemarkEdit(true);

	RECT cell = {};
	RECT view = {};
	if (!ListView_GetSubItemRect(m_listView, row, *column, LVIR_BOUNDS, &cell)
		|| !GetClientRect(m_listView, &view) || !IntersectRect(&cell, &cell, &view))
	{
		return;
	}

	HWND edit = CreateWindowEx(0, WC_EDIT, remarks->Get(path).c_str(),
		WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, cell.left, cell.top,
		GetRectWidth(&cell), GetRectHeight(&cell), m_listView, nullptr, GetModuleHandle(nullptr),
		nullptr);
	if (!edit)
	{
		return;
	}
	if (!SetProp(edit, REMARK_EDITOR_PROPERTY, reinterpret_cast<HANDLE>(this))
		|| !SetWindowSubclass(edit, RemarkEditorProc, REMARK_EDITOR_SUBCLASS_ID,
			reinterpret_cast<DWORD_PTR>(this)))
	{
		RemoveProp(edit, REMARK_EDITOR_PROPERTY);
		DestroyWindow(edit);
		return;
	}

	m_remarkPath = path;
	m_remarkEditor = edit;
	SendMessage(edit, WM_SETFONT, SendMessage(m_listView, WM_GETFONT, 0, 0), TRUE);
	SendMessage(edit, EM_SETLIMITTEXT, RemarkStore::MAX_LENGTH, 0);
	SetFocus(edit);
	SendMessage(edit, EM_SETSEL, 0, -1);
}

void ShellBrowserImpl::FinishRemarkEdit(bool save)
{
	if (!m_remarkEditor)
	{
		return;
	}

	HWND edit = std::exchange(m_remarkEditor, nullptr);
	auto path = std::move(m_remarkPath);
	m_remarkPath.clear();
	auto text = save ? GetWindowString(edit) : std::wstring{};
	RemoveWindowSubclass(edit, RemarkEditorProc, REMARK_EDITOR_SUBCLASS_ID);
	RemoveProp(edit, REMARK_EDITOR_PROPERTY);
	DestroyWindow(edit);
	if (save)
	{
		auto *remarks = m_appServices->GetRemarkStore();
		remarks->Set(path, std::move(text));
		remarks->Save(m_appServices->GetAppController()->GetSaveLocation());
	}
}

LRESULT CALLBACK ShellBrowserImpl::RemarkEditorProc(HWND hwnd, UINT message, WPARAM wParam,
	LPARAM lParam, UINT_PTR subclassId, DWORD_PTR data)
{
	auto *self = reinterpret_cast<ShellBrowserImpl *>(data);
	switch (message)
	{
	case WM_KEYDOWN:
		if (wParam == VK_RETURN || wParam == VK_ESCAPE || wParam == VK_TAB)
		{
			HWND view = self->m_listView;
			self->FinishRemarkEdit(wParam != VK_ESCAPE);
			SetFocus(view);
			return 0;
		}
		break;

	case WM_KILLFOCUS:
		self->FinishRemarkEdit(true);
		return 0;

	case WM_NCDESTROY:
		RemoveProp(hwnd, REMARK_EDITOR_PROPERTY);
		RemoveWindowSubclass(hwnd, RemarkEditorProc, subclassId);
		if (self->m_remarkEditor == hwnd)
		{
			self->m_remarkEditor = nullptr;
			self->m_remarkPath.clear();
		}
		break;
	}
	return DefSubclassProc(hwnd, message, wParam, lParam);
}

void ShellBrowserImpl::RefreshRemarkColumn()
{
	if (m_folderSettings.viewMode == ViewMode::Details && GetColumnIndexByType(ColumnType::Remark))
	{
		InvalidateRect(m_listView, nullptr, FALSE);
	}
}
