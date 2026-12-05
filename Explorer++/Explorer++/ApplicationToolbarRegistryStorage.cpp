// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "ApplicationToolbarRegistryStorage.h"
#include "Application.h"
#include "ApplicationModel.h"
#include "../Helper/RegistrySettings.h"

namespace Applications
{

namespace ApplicationToolbarRegistryStorage
{

namespace
{

const wchar_t APPLICATION_TOOLBAR_KEY_PATH[] = L"ApplicationToolbar";

const wchar_t SETTING_NAME[] = L"Name";
const wchar_t SETTING_COMMAND[] = L"Command";
const wchar_t SETTING_SHOW_NAME_ON_TOOLBAR[] = L"ShowNameOnToolbar";
const wchar_t SETTING_STOCK_ICON[] = L"StockIcon";
const wchar_t SETTING_ICON_PATH[] = L"IconPath";
const wchar_t SETTING_ICON_INDEX[] = L"IconIndex";
const wchar_t SETTING_MAIN_TOOLBAR_INDEX[] = L"MainToolbarIndex";

std::unique_ptr<Application> LoadApplication(HKEY key)
{
	std::wstring name;
	LSTATUS result = RegistrySettings::ReadString(key, SETTING_NAME, name);

	if (result != ERROR_SUCCESS)
	{
		return nullptr;
	}

	std::wstring command;
	result = RegistrySettings::ReadString(key, SETTING_COMMAND, command);

	if (result != ERROR_SUCCESS)
	{
		return nullptr;
	}

	bool showNameOnToolbar;
	result = RegistrySettings::Read32BitValueFromRegistry(key, SETTING_SHOW_NAME_ON_TOOLBAR,
		showNameOnToolbar);

	if (result != ERROR_SUCCESS)
	{
		return nullptr;
	}

	auto application = std::make_unique<Application>(name, command, showNameOnToolbar);
	DWORD icon;
	if (RegistrySettings::Read32BitValueFromRegistry(key, SETTING_STOCK_ICON, icon) == ERROR_SUCCESS
		&& icon < SIID_MAX_ICONS)
	{
		application->SetStockIcon(static_cast<SHSTOCKICONID>(icon));
	}
	std::wstring iconPath;
	int iconIndex = 0;
	if (RegistrySettings::ReadString(key, SETTING_ICON_PATH, iconPath) == ERROR_SUCCESS
		&& !iconPath.empty()
		&& RegistrySettings::Read32BitValueFromRegistry(key, SETTING_ICON_INDEX, iconIndex)
			== ERROR_SUCCESS)
	{
		application->SetIconResource({ std::move(iconPath), iconIndex });
	}
	DWORD index;
	if (RegistrySettings::Read32BitValueFromRegistry(key, SETTING_MAIN_TOOLBAR_INDEX, index)
			== ERROR_SUCCESS
		&& index <= INT_MAX)
	{
		application->SetMainToolbarIndex(static_cast<int>(index));
	}
	return application;
}

void LoadFromKey(HKEY parentKey, ApplicationModel *model)
{
	wil::unique_hkey childKey;
	size_t index = 0;

	while (RegOpenKeyEx(parentKey, std::to_wstring(index).c_str(), 0, KEY_READ, &childKey)
		== ERROR_SUCCESS)
	{
		auto application = LoadApplication(childKey.get());

		if (application)
		{
			model->AddItem(std::move(application));
		}

		index++;
	}
}

void SaveApplication(HKEY key, const Application *application)
{
	RegistrySettings::SaveString(key, SETTING_NAME, application->GetName());
	RegistrySettings::SaveString(key, SETTING_COMMAND, application->GetCommand());
	RegistrySettings::SaveDword(key, SETTING_SHOW_NAME_ON_TOOLBAR,
		application->GetShowNameOnToolbar());
	if (auto icon = application->GetStockIcon())
	{
		RegistrySettings::SaveDword(key, SETTING_STOCK_ICON, static_cast<DWORD>(*icon));
	}
	if (const auto &icon = application->GetIconResource())
	{
		RegistrySettings::SaveString(key, SETTING_ICON_PATH, icon->path);
		RegistrySettings::SaveDword(key, SETTING_ICON_INDEX, static_cast<DWORD>(icon->index));
	}
	if (auto index = application->GetMainToolbarIndex())
	{
		RegistrySettings::SaveDword(key, SETTING_MAIN_TOOLBAR_INDEX, static_cast<DWORD>(*index));
	}
}

void SaveToKey(HKEY parentKey, const ApplicationModel *model)
{
	size_t index = 0;

	for (const auto &application : model->GetItems())
	{
		wil::unique_hkey childKey;
		LSTATUS res = RegCreateKeyEx(parentKey, std::to_wstring(index).c_str(), 0, nullptr,
			REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &childKey, nullptr);

		if (res == ERROR_SUCCESS)
		{
			SaveApplication(childKey.get(), application.get());

			index++;
		}
	}
}

}

void Load(HKEY applicationKey, ApplicationModel *model)
{
	wil::unique_hkey applicationToolbarKey;
	LSTATUS res = RegOpenKeyEx(applicationKey, APPLICATION_TOOLBAR_KEY_PATH, 0, KEY_READ,
		&applicationToolbarKey);

	if (res == ERROR_SUCCESS)
	{
		LoadFromKey(applicationToolbarKey.get(), model);
	}
}

void Save(HKEY applicationKey, const ApplicationModel *model)
{
	wil::unique_hkey applicationToolbarKey;
	LSTATUS res = RegCreateKeyEx(applicationKey, APPLICATION_TOOLBAR_KEY_PATH, 0, nullptr,
		REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &applicationToolbarKey, nullptr);

	if (res == ERROR_SUCCESS)
	{
		SaveToKey(applicationToolbarKey.get(), model);
	}
}

}

}
