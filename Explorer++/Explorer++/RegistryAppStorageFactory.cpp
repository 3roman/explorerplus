// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "RegistryAppStorageFactory.h"
#include "RegistryAppStorage.h"
#include <wil/registry.h>
#include <Shlwapi.h>

namespace
{

void ClearPreviousSettings(HKEY key)
{
	// Remarks are written independently of the session settings.
	for (DWORD index = 0;;)
	{
		wchar_t name[256];
		DWORD length = static_cast<DWORD>(std::size(name));
		if (RegEnumKeyEx(key, index, name, &length, nullptr, nullptr, nullptr, nullptr)
			!= ERROR_SUCCESS)
		{
			break;
		}
		if (_wcsicmp(name, Storage::REGISTRY_REMARKS_KEY_NAME) == 0
			|| _wcsicmp(name, Storage::REGISTRY_TAGS_KEY_NAME) == 0
			|| SHDeleteKey(key, name) != ERROR_SUCCESS)
		{
			++index;
		}
	}

	DWORD maxNameLength = 0;
	if (RegQueryInfoKey(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
			&maxNameLength, nullptr, nullptr, nullptr) == ERROR_SUCCESS)
	{
		std::wstring name(static_cast<size_t>(maxNameLength) + 1, L'\0');
		for (DWORD index = 0;;)
		{
			DWORD length = static_cast<DWORD>(name.size());
			if (RegEnumValue(key, index, name.data(), &length, nullptr, nullptr, nullptr, nullptr)
				!= ERROR_SUCCESS)
			{
				break;
			}
			if (RegDeleteValue(key, name.c_str()) != ERROR_SUCCESS)
			{
				++index;
			}
		}
	}
}

}

std::unique_ptr<RegistryAppStorage> RegistryAppStorageFactory::MaybeCreate(
	const std::wstring &applicationKeyPath, Storage::OperationType operationType)
{
	wil::unique_hkey applicationKey;

	if (operationType == Storage::OperationType::Load)
	{
		applicationKey = OpenKeyForLoad(applicationKeyPath);
	}
	else
	{
		applicationKey = CreateKeyForSave(applicationKeyPath);
		if (applicationKey)
		{
			ClearPreviousSettings(applicationKey.get());
		}
	}

	if (!applicationKey)
	{
		return nullptr;
	}

	return std::make_unique<RegistryAppStorage>(std::move(applicationKey));
}

wil::unique_hkey RegistryAppStorageFactory::OpenKeyForLoad(const std::wstring &applicationKeyPath)
{
	wil::unique_hkey applicationKey;
	HRESULT hr = wil::reg::open_unique_key_nothrow(HKEY_CURRENT_USER, applicationKeyPath.c_str(),
		applicationKey, wil::reg::key_access::read);

	if (FAILED(hr))
	{
		return nullptr;
	}

	return applicationKey;
}

wil::unique_hkey RegistryAppStorageFactory::CreateKeyForSave(const std::wstring &applicationKeyPath)
{
	wil::unique_hkey applicationKey;
	HRESULT hr = wil::reg::create_unique_key_nothrow(HKEY_CURRENT_USER, applicationKeyPath.c_str(),
		applicationKey, wil::reg::key_access::readwrite);

	if (FAILED(hr))
	{
		return nullptr;
	}

	return applicationKey;
}
