// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "ToolsMenu.h"
#include "BrowserCommandController.h"
#include "BrowserView.h"
#include "BrowserWindow.h"
#include "Icon.h"
#include "MainResource.h"
#include "MenuView.h"
#include "ResourceIconModel.h"
#include "ResourceLoader.h"

ToolsMenu::ToolsMenu(MenuView *menuView, const AcceleratorManager *acceleratorManager,
	BrowserWindow *browser, const ResourceLoader *resourceLoader) :
	MenuBase(menuView, acceleratorManager),
	m_browser(browser),
	m_resourceLoader(resourceLoader)
{
	BuildMenu();
}

void ToolsMenu::BuildMenu()
{
	m_rootMenuView->AppendItem(MenuItemParams(m_resourceLoader->LoadString(IDS_TOOLS_SEARCH))
			.SetIconModel(std::make_unique<ResourceIconModel>(Icon::Search, IconSize::Small,
				m_resourceLoader))
			.SetHelpText(m_resourceLoader->LoadString(IDS_TOOLS_SEARCH_HELP_TEXT))
			.SetAcceleratorText(GetAcceleratorTextForId(IDM_TOOLS_SEARCH))
			.SetSelectedCallback([this] { ExecuteBrowserCommand(IDM_TOOLS_SEARCH); }));

	m_rootMenuView->AppendItem(
		MenuItemParams(m_resourceLoader->LoadString(IDS_TOOLS_CUSTOMIZECOLORS))
			.SetIconModel(std::make_unique<ResourceIconModel>(Icon::CustomizeColors,
				IconSize::Small, m_resourceLoader))
			.SetHelpText(m_resourceLoader->LoadString(IDS_TOOLS_CUSTOMIZECOLORS_HELP_TEXT))
			.SetAcceleratorText(GetAcceleratorTextForId(IDM_TOOLS_CUSTOMIZECOLORS))
			.SetSelectedCallback([this] { ExecuteBrowserCommand(IDM_TOOLS_CUSTOMIZECOLORS); }));

	m_rootMenuView->AppendSeparator();

	m_rootMenuView->AppendItem(MenuItemParams(m_resourceLoader->LoadString(IDS_TOOLS_OPTIONS))
			.SetIconModel(std::make_unique<ResourceIconModel>(Icon::Options, IconSize::Small,
				m_resourceLoader))
			.SetHelpText(m_resourceLoader->LoadString(IDS_TOOLS_OPTIONS_HELP_TEXT))
			.SetAcceleratorText(GetAcceleratorTextForId(IDM_TOOLS_OPTIONS))
			.SetSelectedCallback([this] { ExecuteBrowserCommand(IDM_TOOLS_OPTIONS); }));
}

void ToolsMenu::ExecuteBrowserCommand(int command)
{
	m_browser->GetCommandController()->ExecuteCommand(command);
}
