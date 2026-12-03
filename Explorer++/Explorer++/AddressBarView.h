// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include "MainFontSetter.h"
#include "RebarBandView.h"
#include "ViewBase.h"
#include "../Helper/Pidl.h"
#include <optional>
#include <string>
#include <vector>

class AddressBarViewDelegate;
struct Config;

class AddressBarView : public ViewBase, public RebarBandView
{
public:
	struct TextSelection
	{
		DWORD start;
		DWORD end;

		bool operator==(const TextSelection &) const = default;
	};

	AddressBarView(ViewBase *parent, const Config *config);

	void SetDelegate(AddressBarViewDelegate *delegate);

	// RebarBandView
	HWND GetHWND() const override;
	int GetHeight() const override;

	void Focus();
	std::wstring GetText() const;
	bool IsTextModified() const;
	void SelectAllText();
	TextSelection GetSelection() const;
	void UpdateTextAndIcon(const std::optional<std::wstring> &optionalText, int iconIndex);
	void UpdateBreadcrumbs(const PidlAbsolute &pidl);
	void SetUserText(const std::wstring &text);
	void RevertText();
	void ShowDropDown();

	AddressBarViewDelegate *GetDelegateForTesting();
	void SetTextForTesting(const std::wstring &text);

private:
	static HWND CreateAddressBar(ViewBase *parent);

	LRESULT ComboBoxExSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	LRESULT EditSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	LRESULT ParentSubclass(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam);
	LRESULT BreadcrumbSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	void LayoutBreadcrumb();
	void PaintBreadcrumb(HWND hwnd);
	void ShowChildrenMenu(const PidlAbsolute &pidl, const RECT &arrowRect);
	bool BuildFilesystemBreadcrumbs(const PidlAbsolute &pidl);

	HWND GetEditControl() const;
	void OnFontOrDpiUpdated();

	AddressBarViewDelegate *m_delegate = nullptr;
	MainFontSetter m_fontSetter;
	std::wstring m_currentText;
	HWND m_breadcrumb = nullptr;
	struct BreadcrumbItem
	{
		PidlAbsolute pidl;
		std::wstring name;
		std::wstring path;
		int iconIndex = I_IMAGENONE;
		RECT rect = {};
		RECT arrowRect = {};

		PidlAbsolute ResolvePidl() const;
	};
	std::vector<BreadcrumbItem> m_breadcrumbItems;
	int m_hoverIndex = -1;
	bool m_hoverArrow = false;
};
