// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "AddressBarView.h"
#include "AddressBarViewDelegate.h"
#include "SystemFontHelper.h"
#include "TestHelper.h"
#include "../Helper/DpiCompatibility.h"
#include "../Helper/WindowHelper.h"
#include "../Helper/WindowSubclass.h"
#include "../Helper/ShellHelper.h"
#include <Shlwapi.h>
#include <filesystem>

AddressBarView::AddressBarView(ViewBase *parent, const Config *config) :
	ViewBase(CreateAddressBar(parent)),
	m_fontSetter(GetHWND(), config, GetDefaultSystemFontForDefaultDpi())
{
	HIMAGELIST smallIcons;
	BOOL res = Shell_GetImageLists(nullptr, &smallIcons);
	CHECK(res);
	SendMessage(GetHWND(), CBEM_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(smallIcons));

	AddSubclass(std::make_unique<WindowSubclass>(GetHWND(),
		std::bind_front(&AddressBarView::ComboBoxExSubclass, this)));

	auto edit = GetEditControl();
	AddSubclass(std::make_unique<WindowSubclass>(edit,
		std::bind_front(&AddressBarView::EditSubclass, this)));
	m_breadcrumb = CreateWindowEx(0, WC_STATIC, L"", WS_CHILD | WS_VISIBLE | SS_NOTIFY,
		0, 0, 0, 0, GetHWND(), nullptr, GetModuleHandle(nullptr), nullptr);
	CHECK(m_breadcrumb);
	AddSubclass(std::make_unique<WindowSubclass>(m_breadcrumb,
		std::bind_front(&AddressBarView::BreadcrumbSubclass, this)));
	LayoutBreadcrumb();

	HRESULT hr = SHAutoComplete(edit, SHACF_FILESYSTEM | SHACF_AUTOSUGGEST_FORCE_ON);
	DCHECK(SUCCEEDED(hr));

	AddSubclass(std::make_unique<WindowSubclass>(parent->GetHWND(),
		std::bind_front(&AddressBarView::ParentSubclass, this)));

	m_fontSetter.fontUpdatedSignal.AddObserver(
		std::bind(&AddressBarView::OnFontOrDpiUpdated, this));
}

HWND AddressBarView::CreateAddressBar(ViewBase *parent)
{
	// Note that a non 0 height needs to be passed in here. That's because the control will
	// interpret the height as the combined height of the edit control plus dropdown (see
	// https://devblogs.microsoft.com/oldnewthing/20060310-17/?p=31973).
	//
	// If the height is 0, the edit control will still display normally, but the dropdown will
	// seemingly never appear, since its height will be 0.
	return CreateWindowEx(WS_EX_TOOLWINDOW, WC_COMBOBOXEX, L"",
		WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_CLIPSIBLINGS
			| WS_CLIPCHILDREN,
		0, 0, 0, 200, parent->GetHWND(), nullptr, GetModuleHandle(nullptr), nullptr);
}

LRESULT AddressBarView::ComboBoxExSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_DPICHANGED_AFTERPARENT:
		OnFontOrDpiUpdated();
		break;
	case WM_SIZE:
		{
			auto result = DefSubclassProc(hwnd, msg, wParam, lParam);
			LayoutBreadcrumb();
			return result;
		}
	}

	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT AddressBarView::EditSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_KEYDOWN:
		if (m_delegate && m_delegate->OnKeyPressed(static_cast<UINT>(wParam)))
		{
			return 0;
		}
		break;

	case WM_SETFOCUS:
		ShowWindow(m_breadcrumb, SW_HIDE);
		if (m_delegate)
		{
			m_delegate->OnFocused();
		}
		break;
	case WM_KILLFOCUS:
		RevertText();
		break;
	}

	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT AddressBarView::BreadcrumbSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_PAINT:
		PaintBreadcrumb(hwnd);
		return 0;
	case WM_LBUTTONUP:
		{
			POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			for (const auto &item : m_breadcrumbItems)
			{
				if (PtInRect(&item.arrowRect, point))
				{
					auto pidl = item.ResolvePidl();
					if (pidl.HasValue())
					{
						ShowChildrenMenu(pidl, item.arrowRect);
					}
					return 0;
				}
				if (PtInRect(&item.rect, point))
				{
					if (m_delegate)
					{
						auto pidl = item.ResolvePidl();
						if (pidl.HasValue())
						{
							m_delegate->OnBreadcrumbSelected(pidl.Raw());
						}
					}
					return 0;
				}
			}
			Focus();
			SelectAllText();
			return 0;
		}
	case WM_MOUSEMOVE:
		{
			POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			int index = -1;
			bool arrow = false;
			for (size_t i = 0; i < m_breadcrumbItems.size(); ++i)
			{
				if (PtInRect(&m_breadcrumbItems[i].arrowRect, point))
				{
					index = static_cast<int>(i);
					arrow = true;
					break;
				}
				if (PtInRect(&m_breadcrumbItems[i].rect, point))
				{
					index = static_cast<int>(i);
					break;
				}
			}
			if (index != m_hoverIndex || arrow != m_hoverArrow)
			{
				m_hoverIndex = index;
				m_hoverArrow = arrow;
				InvalidateRect(hwnd, nullptr, FALSE);
			}
			TRACKMOUSEEVENT tracking = { sizeof(tracking), TME_LEAVE, hwnd, 0 };
			TrackMouseEvent(&tracking);
			return 0;
		}
	case WM_MOUSELEAVE:
		m_hoverIndex = -1;
		InvalidateRect(hwnd, nullptr, FALSE);
		return 0;
	}
	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void AddressBarView::LayoutBreadcrumb()
{
	if (!m_breadcrumb)
	{
		return;
	}
	RECT rect;
	GetWindowRect(GetEditControl(), &rect);
	MapWindowPoints(HWND_DESKTOP, GetHWND(), reinterpret_cast<POINT *>(&rect), 2);
	if (!m_breadcrumbItems.empty() && m_breadcrumbItems.front().iconIndex >= 0)
	{
		// Cover the combo box's current-folder icon while showing the root icon.
		rect.left = std::min(rect.left, 2L);
	}
	SetWindowPos(m_breadcrumb, HWND_TOP, rect.left, rect.top, rect.right - rect.left,
		rect.bottom - rect.top, SWP_NOACTIVATE);
}

void AddressBarView::PaintBreadcrumb(HWND hwnd)
{
	PAINTSTRUCT paint;
	HDC dc = BeginPaint(hwnd, &paint);
	RECT bounds;
	GetClientRect(hwnd, &bounds);
	FillRect(dc, &bounds, GetSysColorBrush(COLOR_WINDOW));
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
	auto oldFont = SelectObject(dc, reinterpret_cast<HFONT>(SendMessage(GetEditControl(), WM_GETFONT, 0, 0)));

	constexpr int padding = 4;
	constexpr int separatorWidth = 12;
	auto icons = reinterpret_cast<HIMAGELIST>(SendMessage(GetHWND(), CBEM_GETIMAGELIST, 0, 0));
	int iconWidth = 0;
	int iconHeight = 0;
	if (icons)
	{
		ImageList_GetIconSize(icons, &iconWidth, &iconHeight);
	}
	const auto iconSpace = [iconWidth](const BreadcrumbItem &item)
	{ return item.iconIndex >= 0 && iconWidth > 0 ? iconWidth + padding : 0; };
	int totalWidth = padding;
	for (const auto &item : m_breadcrumbItems)
	{
		RECT size = {};
		DrawText(dc, item.name.c_str(), -1, &size, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
		totalWidth += size.right + iconSpace(item) + padding * 2 + separatorWidth;
	}
	int x = std::min(padding, static_cast<int>(bounds.right) - totalWidth);
	HBRUSH hoverBrush = CreateSolidBrush(RGB(224, 238, 250));
	for (size_t i = 0; i < m_breadcrumbItems.size(); ++i)
	{
		auto &item = m_breadcrumbItems[i];
		RECT size = {};
		DrawText(dc, item.name.c_str(), -1, &size, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
		const int space = iconSpace(item);
		item.rect = { x, bounds.top, x + size.right + space + padding * 2, bounds.bottom };
		if (m_hoverIndex == static_cast<int>(i) && !m_hoverArrow)
		{
			FillRect(dc, &item.rect, hoverBrush);
		}
		if (space > 0)
		{
			ImageList_Draw(icons, item.iconIndex, dc, x + padding,
				bounds.top + (GetRectHeight(&bounds) - iconHeight) / 2, ILD_TRANSPARENT);
		}
		RECT textRect = { x + padding + space, bounds.top, item.rect.right - padding, bounds.bottom };
		DrawText(dc, item.name.c_str(), -1, &textRect,
			DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
		x = item.rect.right;
		item.arrowRect = { x, bounds.top, x + separatorWidth, bounds.bottom };
		if (m_hoverIndex == static_cast<int>(i) && m_hoverArrow)
		{
			FillRect(dc, &item.arrowRect, hoverBrush);
		}
		DrawText(dc, L">", -1, &item.arrowRect, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
		x += separatorWidth;
	}
	DeleteObject(hoverBrush);
	SelectObject(dc, oldFont);
	EndPaint(hwnd, &paint);
}

void AddressBarView::ShowChildrenMenu(const PidlAbsolute &pidl, const RECT &arrowRect)
{
	wil::com_ptr_nothrow<IShellItem> shellItem;
	if (FAILED(SHCreateItemFromIDList(pidl.Raw(), IID_PPV_ARGS(&shellItem))))
	{
		return;
	}
	wil::com_ptr_nothrow<IShellFolder> folder;
	if (FAILED(shellItem->BindToHandler(nullptr, BHID_SFObject, IID_PPV_ARGS(&folder))))
	{
		return;
	}
	wil::com_ptr_nothrow<IEnumIDList> enumerator;
	if (FAILED(folder->EnumObjects(GetHWND(), SHCONTF_FOLDERS, &enumerator)) || !enumerator)
	{
		return;
	}
	std::vector<std::pair<std::wstring, PidlAbsolute>> children;
	unique_pidl_child child;
	while (enumerator->Next(1, wil::out_param(child), nullptr) == S_OK)
	{
		PidlAbsolute childPidl(ILCombine(pidl.Raw(), child.get()), Pidl::takeOwnership);
		children.emplace_back(GetDisplayNameWithFallback(childPidl.Raw(), SHGDN_INFOLDER),
			std::move(childPidl));
	}
	std::sort(children.begin(), children.end(),
		[](const auto &left, const auto &right) { return left.first < right.first; });
	HMENU menu = CreatePopupMenu();
	for (size_t i = 0; i < children.size(); ++i)
	{
		AppendMenu(menu, MF_STRING, i + 1, children[i].first.c_str());
	}
	RECT screenRect = arrowRect;
	MapWindowPoints(m_breadcrumb, HWND_DESKTOP, reinterpret_cast<POINT *>(&screenRect), 2);
	int choice = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
		screenRect.left, screenRect.bottom, GetHWND(), nullptr);
	DestroyMenu(menu);
	if (choice > 0 && m_delegate)
	{
		m_delegate->OnBreadcrumbSelected(children[choice - 1].second.Raw());
	}
}

LRESULT AddressBarView::ParentSubclass(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg)
	{
	case WM_NOTIFY:
		if (reinterpret_cast<LPNMHDR>(lParam)->hwndFrom == GetHWND())
		{
			switch (reinterpret_cast<LPNMHDR>(lParam)->code)
			{
			case CBEN_DRAGBEGIN:
				if (m_delegate)
				{
					m_delegate->OnBeginDrag();
				}
				break;
			}
		}
		break;
	}

	return DefSubclassProc(hwnd, uMsg, wParam, lParam);
}

void AddressBarView::SetDelegate(AddressBarViewDelegate *delegate)
{
	m_delegate = delegate;
}

HWND AddressBarView::GetHWND() const
{
	return ViewBase::GetHWND();
}

int AddressBarView::GetHeight() const
{
	RECT rect;
	auto res = GetWindowRect(GetHWND(), &rect);
	CHECK(res);

	return GetRectHeight(&rect);
}

void AddressBarView::Focus()
{
	if (!IsWindowVisible(GetHWND()))
	{
		return;
	}

	ShowWindow(m_breadcrumb, SW_HIDE);
	SetFocus(GetEditControl());
}

std::wstring AddressBarView::GetText() const
{
	return GetWindowString(GetHWND());
}

bool AddressBarView::IsTextModified() const
{
	return SendMessage(GetEditControl(), EM_GETMODIFY, 0, 0);
}

void AddressBarView::SelectAllText()
{
	SendMessage(GetEditControl(), EM_SETSEL, 0, -1);
}

AddressBarView::TextSelection AddressBarView::GetSelection() const
{
	TextSelection selection;
	SendMessage(GetEditControl(), EM_GETSEL, reinterpret_cast<WPARAM>(&selection.start),
		reinterpret_cast<LPARAM>(&selection.end));
	return selection;
}

void AddressBarView::UpdateTextAndIcon(const std::optional<std::wstring> &optionalText,
	int iconIndex)
{
	COMBOBOXEXITEM cbItem = {};
	cbItem.mask = CBEIF_IMAGE | CBEIF_SELECTEDIMAGE | CBEIF_INDENT;
	cbItem.iItem = -1;
	cbItem.iImage = iconIndex;
	cbItem.iSelectedImage = iconIndex;
	cbItem.iIndent = 1;

	if (optionalText)
	{
		WI_SetFlag(cbItem.mask, CBEIF_TEXT);
		cbItem.pszText = const_cast<LPWSTR>(optionalText->c_str());

		m_currentText = *optionalText;
	}

	auto res = SendMessage(GetHWND(), CBEM_SETITEM, 0, reinterpret_cast<LPARAM>(&cbItem));
	DCHECK(res);
	if (optionalText && m_breadcrumb && GetFocus() != GetEditControl())
	{
		ShowWindow(m_breadcrumb, SW_SHOW);
	}
}

void AddressBarView::UpdateBreadcrumbs(const PidlAbsolute &pidl)
{
	m_breadcrumbItems.clear();
	m_hoverIndex = -1;
	if (!BuildFilesystemBreadcrumbs(pidl))
	{
		std::vector<PidlAbsolute> path;
		auto current = pidl;
		path.push_back(current);
		while (current.RemoveLastItem() && !ILIsEmpty(current.Raw()))
		{
			path.push_back(current);
		}
		for (auto it = path.rbegin(); it != path.rend(); ++it)
		{
			m_breadcrumbItems.push_back({ *it, GetDisplayNameWithFallback(it->Raw(), SHGDN_INFOLDER) });
		}
	}
	LayoutBreadcrumb();
	InvalidateRect(m_breadcrumb, nullptr, TRUE);
}

bool AddressBarView::BuildFilesystemBreadcrumbs(const PidlAbsolute &pidl)
{
	wil::unique_cotaskmem_string rawPath;
	if (FAILED(SHGetNameFromIDList(pidl.Raw(), SIGDN_FILESYSPATH, &rawPath))
		&& (FAILED(SHGetNameFromIDList(pidl.Raw(), SIGDN_DESKTOPABSOLUTEPARSING, &rawPath))
			|| !PathIsUNC(rawPath.get())))
	{
		return false;
	}

	std::wstring pathText(rawPath.get());
	if (pathText.starts_with(L"\\\\?\\UNC\\"))
	{
		pathText.replace(0, 8, L"\\\\");
	}
	else if (pathText.starts_with(L"\\\\?\\") && pathText.size() > 6 && pathText[5] == L':')
	{
		pathText.erase(0, 4);
	}

	std::filesystem::path directory(std::move(pathText));
	directory.make_preferred();
	const auto rootName = directory.root_name().native();
	const bool isUnc = rootName.starts_with(L"\\\\");
	if ((isUnc && (rootName == L"\\\\?" || rootName == L"\\\\."))
		|| (!isUnc && (rootName.size() != 2 || rootName.back() != L':'
			|| !directory.has_root_directory())))
	{
		return false;
	}

	auto path = directory.root_path();
	const auto relative = directory.relative_path();
	auto component = relative.begin();
	if (isUnc && component != relative.end() && !component->empty())
	{
		// The server and share together are the navigable root of a UNC path.
		path /= *component++;
	}

	auto label = path.native();
	if (isUnc && label.back() == L'\\')
	{
		label.pop_back();
	}
	int iconIndex = I_IMAGENONE;
	if (FAILED(GetDefaultIcon(isUnc || GetDriveType(path.c_str()) == DRIVE_REMOTE
			? SIID_DRIVENET : SIID_DRIVEFIXED, iconIndex)))
	{
		iconIndex = I_IMAGENONE;
	}
	m_breadcrumbItems.push_back({ {}, std::move(label), path.native(), iconIndex });
	for (; component != relative.end(); ++component)
	{
		if (!component->empty())
		{
			path /= *component;
			m_breadcrumbItems.push_back({ {}, component->native(), path.native() });
		}
	}
	m_breadcrumbItems.back().pidl = pidl;
	return true;
}

PidlAbsolute AddressBarView::BreadcrumbItem::ResolvePidl() const
{
	if (pidl.HasValue())
	{
		return pidl;
	}

	// Resolve only when clicked, so building the bar doesn't probe every network ancestor.
	unique_pidl_absolute resolved;
	if (FAILED(SHParseDisplayName(path.c_str(), nullptr, wil::out_param(resolved), 0, nullptr)))
	{
		return {};
	}
	return PidlAbsolute(resolved.release(), Pidl::takeOwnership);
}

void AddressBarView::SetUserText(const std::wstring &text)
{
	SendMessage(GetHWND(), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str()));
	SendMessage(GetEditControl(), EM_SETMODIFY, true, 0);
}

void AddressBarView::RevertText()
{
	SendMessage(GetHWND(), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(m_currentText.c_str()));
	ShowWindow(m_breadcrumb, SW_SHOW);
}

void AddressBarView::ShowDropDown()
{
	if (!IsWindowVisible(GetHWND()))
	{
		return;
	}

	Focus();
	SendMessage(GetHWND(), CB_SHOWDROPDOWN, true, 0);
}

HWND AddressBarView::GetEditControl() const
{
	return reinterpret_cast<HWND>(SendMessage(GetHWND(), CBEM_GETEDITCONTROL, 0, 0));
}

void AddressBarView::OnFontOrDpiUpdated()
{
	LayoutBreadcrumb();
	InvalidateRect(m_breadcrumb, nullptr, TRUE);
	NotifySizeRequirementsChanged();
}

AddressBarViewDelegate *AddressBarView::GetDelegateForTesting()
{
	CHECK(IsInTest());
	return m_delegate;
}

void AddressBarView::SetTextForTesting(const std::wstring &text)
{
	CHECK(IsInTest());
	SendMessage(GetHWND(), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str()));
	SendMessage(GetEditControl(), EM_SETMODIFY, TRUE, 0);
}
