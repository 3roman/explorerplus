// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "FileProgressSink.h"
#include "../Helper/FileActionHandler.h"
#include "../Helper/Helper.h"
#include "../Helper/ShellHelper.h"
#include <wil/com.h>
#include <sherrors.h>

namespace
{
bool IsOperationError(HRESULT result)
{
	return FAILED(result) && result != E_ABORT && result != HRESULT_FROM_WIN32(ERROR_CANCELLED)
		&& result != COPYENGINE_E_USER_CANCELLED && result != COPYENGINE_E_CANCELLED;
}
}

void ShowFileOperationError(HWND owner, const wchar_t *title, HRESULT error,
	std::wstring_view itemName)
{
	if (!IsOperationError(error) || !IsWindow(owner))
	{
		return;
	}

	std::wstring message;
	if (!itemName.empty())
	{
		message = L"\"" + std::wstring(itemName) + L"\"\n\n";
	}

	const DWORD code = HRESULT_FACILITY(error) == FACILITY_WIN32
		? HRESULT_CODE(error)
		: static_cast<DWORD>(error);
	if (code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION
		|| code == ERROR_USER_MAPPED_FILE || error == COPYENGINE_E_SHARING_VIOLATION_SRC
		|| error == COPYENGINE_E_SHARING_VIOLATION_DEST)
	{
		message += L"The file or folder is in use by another program. Close it and try again.";
	}
	else if (auto explanation = GetLastErrorMessage(code))
	{
		message += *explanation;
	}
	else
	{
		wchar_t formatted[16];
		swprintf_s(formatted, L"0x%08lX", static_cast<unsigned long>(error));
		message += L"Windows could not complete the operation. Error: ";
		message += formatted;
	}

	MessageBox(GetAncestor(owner, GA_ROOT), message.c_str(), title, MB_OK | MB_ICONWARNING);
}

void DeleteShellItemsWithFeedback(FileActionHandler *handler, HWND owner,
	const std::vector<PCIDLIST_ABSOLUTE> &items, bool permanent)
{
	HRESULT itemError = S_OK;
	wil::unique_cotaskmem_string itemName;
	auto sink = winrt::make_self<FileProgressSink>();
	sink->SetDeleteFailureObserver([&](IShellItem *item, HRESULT result)
	{
		if (!IsOperationError(itemError) && IsOperationError(result))
		{
			itemError = result;
			if (item)
			{
				item->GetDisplayName(SIGDN_NORMALDISPLAY, wil::out_param(itemName));
			}
		}
	});

	const auto result = handler->DeleteFiles(owner, items, permanent, false, sink.get());
	ShowFileOperationError(owner, L"Cannot delete", IsOperationError(itemError) ? itemError : result,
		itemName ? std::wstring_view(itemName.get()) : std::wstring_view{});
}

void FileProgressSink::SetPostNewItemObserver(
	std::function<void(PIDLIST_ABSOLUTE)> postNewItemObserver)
{
	m_postNewItemObserver = postNewItemObserver;
}

void FileProgressSink::SetDeleteFailureObserver(std::function<void(IShellItem *, HRESULT)> observer)
{
	m_deleteFailureObserver = std::move(observer);
}

HRESULT STDMETHODCALLTYPE FileProgressSink::StartOperations()
{
	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::FinishOperations(HRESULT hrResult)
{
	if (m_deleteFailureObserver && IsOperationError(hrResult))
	{
		m_deleteFailureObserver(nullptr, hrResult);
	}

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PreRenameItem(DWORD dwFlags, IShellItem *psiItem,
	LPCWSTR pszNewName)
{
	UNREFERENCED_PARAMETER(dwFlags);
	UNREFERENCED_PARAMETER(psiItem);
	UNREFERENCED_PARAMETER(pszNewName);

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PostRenameItem(DWORD dwFlags, IShellItem *psiItem,
	LPCWSTR pszNewName, HRESULT hrRename, IShellItem *psiNewlyCreated)
{
	UNREFERENCED_PARAMETER(dwFlags);
	UNREFERENCED_PARAMETER(psiItem);
	UNREFERENCED_PARAMETER(pszNewName);
	UNREFERENCED_PARAMETER(hrRename);
	UNREFERENCED_PARAMETER(psiNewlyCreated);

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PreMoveItem(DWORD dwFlags, IShellItem *psiItem,
	IShellItem *psiDestinationFolder, LPCWSTR pszNewName)
{
	UNREFERENCED_PARAMETER(dwFlags);
	UNREFERENCED_PARAMETER(psiItem);
	UNREFERENCED_PARAMETER(psiDestinationFolder);
	UNREFERENCED_PARAMETER(pszNewName);

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PostMoveItem(DWORD dwFlags, IShellItem *psiItem,
	IShellItem *psiDestinationFolder, LPCWSTR pszNewName, HRESULT hrMove,
	IShellItem *psiNewlyCreated)
{
	UNREFERENCED_PARAMETER(dwFlags);
	UNREFERENCED_PARAMETER(psiItem);
	UNREFERENCED_PARAMETER(psiDestinationFolder);
	UNREFERENCED_PARAMETER(pszNewName);
	UNREFERENCED_PARAMETER(hrMove);
	UNREFERENCED_PARAMETER(psiNewlyCreated);

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PreCopyItem(DWORD dwFlags, IShellItem *psiItem,
	IShellItem *psiDestinationFolder, LPCWSTR pszNewName)
{
	UNREFERENCED_PARAMETER(dwFlags);
	UNREFERENCED_PARAMETER(psiItem);
	UNREFERENCED_PARAMETER(psiDestinationFolder);
	UNREFERENCED_PARAMETER(pszNewName);

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PostCopyItem(DWORD dwFlags, IShellItem *psiItem,
	IShellItem *psiDestinationFolder, LPCWSTR pszNewName, HRESULT hrCopy,
	IShellItem *psiNewlyCreated)
{
	UNREFERENCED_PARAMETER(dwFlags);
	UNREFERENCED_PARAMETER(psiItem);
	UNREFERENCED_PARAMETER(psiDestinationFolder);
	UNREFERENCED_PARAMETER(pszNewName);
	UNREFERENCED_PARAMETER(hrCopy);
	UNREFERENCED_PARAMETER(psiNewlyCreated);

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PreDeleteItem(DWORD dwFlags, IShellItem *psiItem)
{
	UNREFERENCED_PARAMETER(dwFlags);
	UNREFERENCED_PARAMETER(psiItem);

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PostDeleteItem(DWORD dwFlags, IShellItem *psiItem,
	HRESULT hrDelete, IShellItem *psiNewlyCreated)
{
	UNREFERENCED_PARAMETER(dwFlags);
	UNREFERENCED_PARAMETER(psiNewlyCreated);

	if (m_deleteFailureObserver && IsOperationError(hrDelete))
	{
		m_deleteFailureObserver(psiItem, hrDelete);
	}

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PreNewItem(DWORD dwFlags,
	IShellItem *psiDestinationFolder, LPCWSTR pszNewName)
{
	UNREFERENCED_PARAMETER(dwFlags);
	UNREFERENCED_PARAMETER(psiDestinationFolder);
	UNREFERENCED_PARAMETER(pszNewName);

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PostNewItem(DWORD dwFlags,
	IShellItem *psiDestinationFolder, LPCWSTR pszNewName, LPCWSTR pszTemplateName,
	DWORD dwFileAttributes, HRESULT hrNew, IShellItem *psiNewItem)
{
	UNREFERENCED_PARAMETER(dwFlags);
	UNREFERENCED_PARAMETER(psiDestinationFolder);
	UNREFERENCED_PARAMETER(pszNewName);
	UNREFERENCED_PARAMETER(pszTemplateName);
	UNREFERENCED_PARAMETER(dwFileAttributes);

	if (!m_postNewItemObserver)
	{
		return S_OK;
	}

	// When attempting to create a folder in a location where the total path length would exceed
	// MAX_PATH, the operation will fail, with hrNew being set to a value of 0x0027000b. That's
	// greater than 0, which means that FAILED(hrNew) will return false. In that case, psiNewItem
	// will be NULL, which will cause a crash if an attempt is made to use it. So, rather than using
	// FAILED, a check is performed against S_OK directly, which is the value used when successful.
	if (hrNew != S_OK)
	{
		return S_OK;
	}

	wil::com_ptr_nothrow<IUnknown> unknown;
	HRESULT hr = psiNewItem->QueryInterface(IID_IUnknown, reinterpret_cast<void **>(&unknown));

	if (FAILED(hr))
	{
		return S_OK;
	}

	unique_pidl_absolute pidl;
	hr = SHGetIDListFromObject(unknown.get(), wil::out_param(pidl));

	if (FAILED(hr))
	{
		return S_OK;
	}

	m_postNewItemObserver(pidl.get());

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::UpdateProgress(UINT iWorkTotal, UINT iWorkSoFar)
{
	UNREFERENCED_PARAMETER(iWorkTotal);
	UNREFERENCED_PARAMETER(iWorkSoFar);

	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::ResetTimer()
{
	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::PauseTimer()
{
	return S_OK;
}

HRESULT STDMETHODCALLTYPE FileProgressSink::ResumeTimer()
{
	return S_OK;
}
