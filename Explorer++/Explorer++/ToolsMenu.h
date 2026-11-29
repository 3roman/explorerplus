// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include "MenuBase.h"
class BrowserWindow;
class ResourceLoader;

class ToolsMenu : public MenuBase
{
public:
	ToolsMenu(MenuView *menuView, const AcceleratorManager *acceleratorManager,
		BrowserWindow *browser, const ResourceLoader *resourceLoader);

private:
	void BuildMenu();

	void ExecuteBrowserCommand(int command);

	BrowserWindow *const m_browser;
	const ResourceLoader *const m_resourceLoader;
};
