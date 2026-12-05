// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "ApplicationContextMenu.h"
#include "AppInfo.h"
#include "ApplicationEditorDialog.h"
#include "ApplicationExecutor.h"
#include "ApplicationModel.h"
#include "BrowserView.h"
#include "BrowserWindow.h"
#include "MainResource.h"
#include "MenuView.h"
#include "ResourceLoader.h"
#include "StockIconModel.h"
#include <algorithm>
#include <filesystem>

namespace Applications
{

ApplicationContextMenu::ApplicationContextMenu(MenuView *menuView,
	const AcceleratorManager *acceleratorManager, ApplicationModel *model, Application *application,
	ApplicationExecutor *applicationExecutor, const BrowserWindow *browser,
	const ResourceLoader *resourceLoader) :
	MenuBase(menuView, acceleratorManager),
	m_model(model),
	m_application(application),
	m_applicationExecutor(applicationExecutor),
	m_browser(browser),
	m_resourceLoader(resourceLoader)
{
	BuildMenu();
}

void ApplicationContextMenu::BuildMenu()
{
	m_rootMenuView->AppendItem(
		MenuItemParams(m_resourceLoader->LoadString(IDS_APPLICATION_CONTEXT_MENU_OPEN))
			.SetHelpText(m_resourceLoader->LoadString(IDS_APPLICATION_CONTEXT_MENU_OPEN_HELP_TEXT))
			.SetSelectedCallback([this] { OnOpen(); }));

	m_rootMenuView->AppendSeparator();

	m_rootMenuView->AppendItem(
		MenuItemParams(m_resourceLoader->LoadString(IDS_APPLICATION_CONTEXT_MENU_NEW))
			.SetHelpText(m_resourceLoader->LoadString(IDS_APPLICATION_CONTEXT_MENU_NEW_HELP_TEXT))
			.SetSelectedCallback([this] { OnNew(); }));

	m_rootMenuView->AppendSeparator();

	m_rootMenuView->AppendItem(
		MenuItemParams(m_resourceLoader->LoadString(IDS_APPLICATION_CONTEXT_MENU_DELETE))
			.SetHelpText(
				m_resourceLoader->LoadString(IDS_APPLICATION_CONTEXT_MENU_DELETE_HELP_TEXT))
			.SetSelectedCallback([this] { OnDelete(); }));

	m_rootMenuView->AppendItem(
		MenuItemParams(m_resourceLoader->LoadString(IDS_APPLICATION_CONTEXT_MENU_PROPERTIES))
			.SetHelpText(
				m_resourceLoader->LoadString(IDS_APPLICATION_CONTEXT_MENU_PROPERTIES_HELP_TEXT))
			.SetSelectedCallback([this] { OnShowProperties(); }));

	auto *icons = m_rootMenuView->AppendSubMenu(SubMenuItemParams(L"Change icon"));
	icons->AppendItem(MenuItemParams(L"Use file icon")
			.SetCheckedCallback(
				[this] { return !m_application->GetStockIcon() && !m_application->GetIconResource(); })
			.SetSelectedCallback([this] { m_application->SetStockIcon(std::nullopt); }));
	icons->AppendItem(MenuItemParams(L"Browse for icons...")
			.SetCheckedCallback([this] { return m_application->GetIconResource().has_value(); })
			.SetSelectedCallback([this] { OnBrowseIcon(); }));
	icons->AppendItem(MenuItemParams(L"user32.dll...")
			.SetSelectedCallback([this] { OnBrowseIcon(L"user32.dll"); }));
	icons->AppendItem(MenuItemParams(L"shell32.dll...")
			.SetSelectedCallback([this] { OnBrowseIcon(L"shell32.dll"); }));
	icons->AppendItem(MenuItemParams(L"imageres.dll...")
			.SetSelectedCallback([this] { OnBrowseIcon(L"imageres.dll"); }));
	icons->AppendSeparator();

	constexpr struct
	{
		SHSTOCKICONID id;
		const wchar_t *label;
	} stockIcons[] = {
		{ SIID_APPLICATION, L"Application" },
		{ SIID_DOCNOASSOC, L"Document" },
		{ SIID_FOLDER, L"Folder" },
		{ SIID_DRIVEFIXED, L"Local drive" },
		{ SIID_DRIVENET, L"Network drive" },
		{ SIID_DESKTOPPC, L"Computer" },
		{ SIID_WORLD, L"Globe" },
		{ SIID_FIND, L"Search" },
		{ SIID_ZIPFILE, L"Archive" },
		{ SIID_IMAGEFILES, L"Image" },
		{ SIID_AUDIOFILES, L"Audio" },
		{ SIID_VIDEOFILES, L"Video" },
		{ SIID_SHIELD, L"Shield" },
		{ SIID_LOCK, L"Lock" },
		{ SIID_PRINTER, L"Printer" },
		{ SIID_RECYCLER, L"Recycle Bin" },
	};

	for (const auto &icon : stockIcons)
	{
		icons->AppendItem(MenuItemParams(icon.label)
				.SetIconModel(std::make_unique<StockIconModel>(icon.id, IconSize::Small))
				.SetCheckedCallback([this, id = icon.id] { return m_application->GetStockIcon() == id; })
				.SetSelectedCallback([this, id = icon.id] { m_application->SetStockIcon(id); }));
	}
}

void ApplicationContextMenu::OnBrowseIcon(const wchar_t *systemLibrary)
{
	std::wstring source;
	int index = 0;
	if (const auto &current = m_application->GetIconResource(); current && !systemLibrary)
	{
		source = current->path;
		index = current->index;
	}
	else
	{
		wchar_t systemDirectory[MAX_PATH];
		const auto length = GetSystemDirectory(systemDirectory, ARRAYSIZE(systemDirectory));
		if (length == 0 || length >= ARRAYSIZE(systemDirectory))
		{
			return;
		}
		source = (std::filesystem::path(systemDirectory)
			/ (systemLibrary ? systemLibrary : L"imageres.dll")).native();
	}

	wchar_t path[MAX_PATH]{};
	if (source.size() >= ARRAYSIZE(path))
	{
		return;
	}
	std::ranges::copy(source, path);
	auto owner = m_browser->GetView()->GetHWND();
	if (PickIconDlg(owner, path, ARRAYSIZE(path), &index) != 1)
	{
		return;
	}

	wchar_t expandedPath[MAX_PATH];
	const auto length = ExpandEnvironmentStrings(path, expandedPath, ARRAYSIZE(expandedPath));
	if (length == 0 || length > ARRAYSIZE(expandedPath)
		|| !std::filesystem::path(expandedPath).is_absolute())
	{
		return;
	}

	m_application->SetIconResource({ expandedPath, index });
}

void ApplicationContextMenu::OnOpen()
{
	m_applicationExecutor->Execute(m_application);
}

void ApplicationContextMenu::OnNew()
{
	auto index = m_model->GetItemIndex(m_application);

	auto *editorDialog =
		ApplicationEditorDialog::Create(m_browser->GetView()->GetHWND(), m_resourceLoader, m_model,
			ApplicationEditorDialog::EditDetails::AddNewApplication(
				std::make_unique<Application>(L"", L""), index));
	editorDialog->ShowModalDialog();
}

void ApplicationContextMenu::OnDelete()
{
	std::wstring message = m_resourceLoader->LoadString(IDS_APPLICATIONBUTTON_DELETE);
	int messageBoxReturn = MessageBox(m_browser->GetView()->GetHWND(), message.c_str(),
		AppInfo::NAME, MB_YESNO | MB_ICONINFORMATION | MB_DEFBUTTON2);

	if (messageBoxReturn != IDYES)
	{
		return;
	}

	m_model->RemoveItem(m_application);
}

void ApplicationContextMenu::OnShowProperties()
{
	auto *editorDialog =
		ApplicationEditorDialog::Create(m_browser->GetView()->GetHWND(), m_resourceLoader, m_model,
			ApplicationEditorDialog::EditDetails::EditApplication(m_application));
	editorDialog->ShowModalDialog();
}

}
