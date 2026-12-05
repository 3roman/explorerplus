// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only

#include "stdafx.h"
#include "TagsOptionsPage.h"
#include "MainResource.h"
#include "../Helper/DpiCompatibility.h"
#include "../Helper/ResizableDialogHelper.h"
#include "../Helper/WindowHelper.h"
#include <commdlg.h>

namespace
{
constexpr COLORREF TAG_COLORS[] = {
	RGB(227, 81, 82), RGB(238, 144, 59), RGB(205, 172, 49), RGB(47, 152, 109),
	RGB(58, 143, 205), RGB(146, 79, 247), RGB(208, 98, 161)
};
}

TagsOptionsPage::TagsOptionsPage(HWND parent, const ResourceLoader *resourceLoader, Config *config,
	SettingChangedCallback callback, HWND tooltipWindow, TagStore *tags,
	const AppController *appController) :
	OptionsPage(IDD_OPTIONS_TAGS, IDS_OPTIONS_TAGS_TITLE, parent, resourceLoader, config,
		std::move(callback), tooltipWindow),
	m_tags(tags),
	m_appController(appController)
{
}

std::unique_ptr<ResizableDialogHelper> TagsOptionsPage::InitializeResizeDialogHelper()
{
	std::vector<ResizableDialogControl> controls;
	controls.emplace_back(GetDlgItem(GetDialog(), IDC_TAGS_LIST), MovingType::None,
		SizingType::Horizontal);
	controls.emplace_back(GetDlgItem(GetDialog(), IDC_TAGS_NAME), MovingType::None,
		SizingType::Horizontal);
	return std::make_unique<ResizableDialogHelper>(GetDialog(), controls);
}

void TagsOptionsPage::InitializeControls()
{
	SendDlgItemMessage(GetDialog(), IDC_TAGS_NAME, EM_SETLIMITTEXT, TagStore::MAX_NAME, 0);
	m_connection = m_tags->changed.connect([this] { LoadDefinitions(); });
	LoadDefinitions();
	UpdateControls();
}

void TagsOptionsPage::LoadDefinitions()
{
	if (!m_loaded && m_tags->IsReady())
	{
		m_loaded = true;
		m_draft = m_tags->GetDefinitions();
		ReloadList(m_draft.empty() ? -1 : 0);
	}
}

int TagsOptionsPage::SelectedRow() const
{
	return static_cast<int>(SendDlgItemMessage(GetDialog(), IDC_TAGS_LIST, LB_GETCURSEL, 0, 0));
}

void TagsOptionsPage::UpdateControls()
{
	const int selected = SelectedRow();
	const bool hasSelection = selected >= 0 && static_cast<size_t>(selected) < m_draft.size();
	m_updatingControls = true;
	SetDlgItemText(GetDialog(), IDC_TAGS_NAME, hasSelection ? m_draft[selected].name.c_str() : L"");
	m_updatingControls = false;
	EnableWindow(GetDlgItem(GetDialog(), IDC_TAGS_NAME), hasSelection);
	EnableWindow(GetDlgItem(GetDialog(), IDC_TAGS_COLOR), hasSelection);
	EnableWindow(GetDlgItem(GetDialog(), IDC_TAGS_REMOVE), hasSelection);
	EnableWindow(GetDlgItem(GetDialog(), IDC_TAGS_ADD),
		m_loaded && m_draft.size() < TagStore::MAX_TAGS);
}

void TagsOptionsPage::ReloadList(int selection)
{
	auto list = GetDlgItem(GetDialog(), IDC_TAGS_LIST);
	SendMessage(list, LB_RESETCONTENT, 0, 0);
	for (const auto &tag : m_draft)
	{
		SendMessage(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(tag.name.c_str()));
	}
	SendMessage(list, LB_SETCURSEL, selection, 0);
	UpdateControls();
}

void TagsOptionsPage::AddTag()
{
	if (!m_loaded || m_draft.size() >= TagStore::MAX_TAGS)
	{
		return;
	}
	auto id = TagStore::CreateId();
	if (id.empty())
	{
		return;
	}
	auto name = std::wstring(L"New tag");
	for (int n = 2; std::any_of(m_draft.begin(), m_draft.end(), [&name](const FileTag &tag)
		{ return _wcsicmp(tag.name.c_str(), name.c_str()) == 0; }); ++n)
	{
		name = L"New tag " + std::to_wstring(n);
	}
	auto color = TAG_COLORS[m_draft.size() % std::size(TAG_COLORS)];
	m_draft.push_back({ std::move(id), std::move(name), color });
	ReloadList(static_cast<int>(m_draft.size()) - 1);
	auto edit = GetDlgItem(GetDialog(), IDC_TAGS_NAME);
	SetFocus(edit);
	SendMessage(edit, EM_SETSEL, 0, -1);
	m_settingChangedCallback();
}

void TagsOptionsPage::RemoveTag()
{
	const int row = SelectedRow();
	if (row < 0)
	{
		return;
	}
	if (MessageBox(GetDialog(), L"Remove this tag from all files and folders?", L"Remove Tag",
			MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
	{
		return;
	}
	m_draft.erase(m_draft.begin() + row);
	ReloadList(std::min(row, static_cast<int>(m_draft.size()) - 1));
	m_settingChangedCallback();
}

void TagsOptionsPage::ChooseTagColor()
{
	const int row = SelectedRow();
	if (row < 0)
	{
		return;
	}
	static COLORREF customColors[16]{};
	CHOOSECOLOR choice = {};
	choice.lStructSize = sizeof(choice);
	choice.hwndOwner = GetDialog();
	choice.rgbResult = m_draft[row].color;
	choice.lpCustColors = customColors;
	choice.Flags = CC_RGBINIT | CC_FULLOPEN;
	if (ChooseColor(&choice) && choice.rgbResult != m_draft[row].color)
	{
		m_draft[row].color = choice.rgbResult;
		InvalidateRect(GetDlgItem(GetDialog(), IDC_TAGS_LIST), nullptr, TRUE);
		m_settingChangedCallback();
	}
}

void TagsOptionsPage::UpdateTagName()
{
	const int row = SelectedRow();
	if (m_updatingControls || row < 0)
	{
		return;
	}
	auto name = GetWindowString(GetDlgItem(GetDialog(), IDC_TAGS_NAME));
	TrimString(name, L" \t");
	if (name.empty() || name == m_draft[row].name
		|| std::any_of(m_draft.begin(), m_draft.end(), [&](const FileTag &tag)
			{ return &tag != &m_draft[row] && _wcsicmp(tag.name.c_str(), name.c_str()) == 0; }))
	{
		return;
	}
	m_draft[row].name = std::move(name);
	auto list = GetDlgItem(GetDialog(), IDC_TAGS_LIST);
	SendMessage(list, LB_DELETESTRING, row, 0);
	SendMessage(list, LB_INSERTSTRING, row, reinterpret_cast<LPARAM>(m_draft[row].name.c_str()));
	SendMessage(list, LB_SETCURSEL, row, 0);
	m_settingChangedCallback();
}

void TagsOptionsPage::OnCommand(WPARAM wParam, LPARAM)
{
	switch (LOWORD(wParam))
	{
	case IDC_TAGS_LIST:
		if (HIWORD(wParam) == LBN_SELCHANGE)
		{
			UpdateControls();
		}
		break;
	case IDC_TAGS_NAME:
		if (HIWORD(wParam) == EN_CHANGE)
		{
			UpdateTagName();
		}
		else if (HIWORD(wParam) == EN_KILLFOCUS)
		{
			UpdateControls();
		}
		break;
	case IDC_TAGS_ADD:
		AddTag();
		break;
	case IDC_TAGS_REMOVE:
		RemoveTag();
		break;
	case IDC_TAGS_COLOR:
		ChooseTagColor();
		break;
	}
}

INT_PTR TagsOptionsPage::DialogProcExtra(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
	if (wParam == IDC_TAGS_LIST && msg == WM_MEASUREITEM)
	{
		auto *measure = reinterpret_cast<MEASUREITEMSTRUCT *>(lParam);
		measure->itemHeight = DpiCompatibility::GetInstance().ScaleValue(dlg, 22);
		return TRUE;
	}
	if (wParam == IDC_TAGS_LIST && msg == WM_DRAWITEM)
	{
		DrawRow(*reinterpret_cast<const DRAWITEMSTRUCT *>(lParam));
		return TRUE;
	}
	return FALSE;
}

void TagsOptionsPage::DrawRow(const DRAWITEMSTRUCT &draw) const
{
	if (draw.itemID >= m_draft.size())
	{
		return;
	}
	const auto &tag = m_draft[draw.itemID];
	const bool selected = (draw.itemState & ODS_SELECTED) != 0;
	FillRect(draw.hDC, &draw.rcItem, GetSysColorBrush(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW));
	auto &dpi = DpiCompatibility::GetInstance();
	const int size = dpi.ScaleValue(draw.hwndItem, 10);
	const int inset = dpi.ScaleValue(draw.hwndItem, 6);
	const LONG y = draw.rcItem.top + (draw.rcItem.bottom - draw.rcItem.top - size) / 2;
	const LONG x = draw.rcItem.left + inset;
	RECT chip{ x, y, x + size, y + size };
	wil::unique_hbrush brush(CreateSolidBrush(tag.color));
	FillRect(draw.hDC, &chip, brush.get());
	RECT label = draw.rcItem;
	label.left = chip.right + inset;
	SetBkMode(draw.hDC, TRANSPARENT);
	SetTextColor(draw.hDC, GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
	DrawText(draw.hDC, tag.name.c_str(), -1, &label,
		DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
	if (draw.itemState & ODS_FOCUS)
	{
		DrawFocusRect(draw.hDC, &draw.rcItem);
	}
}

void TagsOptionsPage::SaveSettings()
{
	if (m_loaded)
	{
		m_tags->SetDefinitions(m_draft);
		m_tags->Save(m_appController->GetSaveLocation());
	}
}
