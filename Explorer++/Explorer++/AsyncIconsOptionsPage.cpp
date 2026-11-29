// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "AsyncIconsOptionsPage.h"
#include "Config.h"
#include "MainResource.h"
#include "../Helper/ResizableDialogHelper.h"
#include "../Helper/WindowHelper.h"

AsyncIconsOptionsPage::AsyncIconsOptionsPage(HWND parent, const ResourceLoader *resourceLoader,
	Config *config, SettingChangedCallback settingChangedCallback, HWND tooltipWindow) :
	OptionsPage(IDD_OPTIONS_ASYNC_ICONS, IDS_OPTIONS_ASYNC_ICONS_TITLE, parent, resourceLoader,
		config, std::move(settingChangedCallback), tooltipWindow)
{
}

std::unique_ptr<ResizableDialogHelper> AsyncIconsOptionsPage::InitializeResizeDialogHelper()
{
	std::vector<ResizableDialogControl> controls;
	controls.emplace_back(GetDlgItem(GetDialog(), IDC_ASYNC_ICON_PATTERNS), MovingType::None,
		SizingType::Horizontal);
	return std::make_unique<ResizableDialogHelper>(GetDialog(), controls);
}

void AsyncIconsOptionsPage::InitializeControls()
{
	auto edit = GetDlgItem(GetDialog(), IDC_ASYNC_ICON_PATTERNS);
	SetWindowText(edit, m_config->asyncIconPatterns.get().c_str());
	SendMessage(edit, EM_SETCUEBANNER, false, reinterpret_cast<LPARAM>(L"*.prs;*.pbu*"));
}

void AsyncIconsOptionsPage::OnCommand(WPARAM wParam, LPARAM)
{
	if (LOWORD(wParam) == IDC_ASYNC_ICON_PATTERNS && HIWORD(wParam) == EN_CHANGE)
	{
		m_settingChangedCallback();
	}
}

void AsyncIconsOptionsPage::SaveSettings()
{
	m_config->asyncIconPatterns = GetWindowString(GetDlgItem(GetDialog(), IDC_ASYNC_ICON_PATTERNS));
}
