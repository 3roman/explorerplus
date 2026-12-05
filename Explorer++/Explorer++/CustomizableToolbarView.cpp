// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "CustomizableToolbarView.h"
#include "TestHelper.h"
#include <algorithm>

CustomizableToolbarView::CustomizableToolbarView(ViewBase *parent, DWORD style, DWORD extendedStyle,
	MenuHelpTextHost *menuHelpTextHost, const Config *config) :
	ToolbarViewBase(parent, style, extendedStyle, menuHelpTextHost, config)
{
}

void CustomizableToolbarView::InitializeAvailableButtons(
	std::vector<std::unique_ptr<ToolbarButton>> buttons)
{
	CHECK(!m_availableButtonsInitialized);

	int idCounter = INITIAL_ID;

	for (auto &button : buttons)
	{
		button->SetParent(this);
		m_availableButtons.push_back({ idCounter++, std::move(button) });
	}

	m_availableButtonsInitialized = true;
	m_nextPinnedId = idCounter;
}

void CustomizableToolbarView::SetDefaultItems(const std::vector<ToolbarItem> &items)
{
	CHECK(m_availableButtonsInitialized);

	m_defaultItems = items;
}

void CustomizableToolbarView::SetItems(const std::vector<ToolbarItem> &items)
{
	CHECK(m_availableButtonsInitialized);

	ClearExistingButtons();

	size_t index = 0;

	for (const auto &item : items)
	{
		if (item.IsButton())
		{
			auto *button = item.GetButton();
			AddButton(GetButtonId(button), button, index);
		}
		else
		{
			AddSeparator(index);
		}

		index++;
	}
}

void CustomizableToolbarView::StartCustomization()
{
	SendMessage(GetHWND(), TB_CUSTOMIZE, 0, 0);
}

ToolbarButton *CustomizableToolbarView::AddPinnedButton(std::unique_ptr<ToolbarButton> button,
	size_t index)
{
	CHECK(m_availableButtonsInitialized);
	button->SetParent(this);
	auto *rawButton = button.get();
	const int id = m_nextPinnedId++;
	m_pinnedButtons.push_back({ id, std::move(button) });
	AddButton(id, rawButton, std::min(index, GetNumButtons()));
	return rawButton;
}

void CustomizableToolbarView::RemovePinnedButton(const ToolbarButton *button)
{
	auto it = std::ranges::find(m_pinnedButtons, button,
		[](const auto &entry) { return entry.button.get(); });
	CHECK(it != m_pinnedButtons.end());

	const auto index = SendMessage(GetHWND(), TB_COMMANDTOINDEX, it->id, 0);
	if (index >= 0)
	{
		SendMessage(GetHWND(), TB_DELETEBUTTON, index, 0);
	}
	m_pinnedButtons.erase(it);
	NotifySizeRequirementsChanged();
}

std::optional<LRESULT> CustomizableToolbarView::MaybeHandleNotification(NMHDR *notification)
{
	switch (notification->code)
	{
	case TBN_QUERYINSERT:
		return true;

	case TBN_QUERYDELETE:
	{
		const auto *details = reinterpret_cast<NMTOOLBAR *>(notification);
		return std::ranges::none_of(m_pinnedButtons, [details](const auto &entry)
			{ return entry.id == details->iItem || entry.id == details->tbButton.idCommand; });
	}

	case TBN_GETBUTTONINFO:
		return OnGetButtonInfo(reinterpret_cast<NMTOOLBAR *>(notification));

	case TBN_RESET:
		OnReset();
		return 0;

	case TBN_TOOLBARCHANGE:
		OnButtonsChanged();
		return 0;

	case TBN_INITCUSTOMIZE:
		return TBNRF_HIDEHELP;
	}

	return std::nullopt;
}

bool CustomizableToolbarView::OnGetButtonInfo(NMTOOLBAR *data)
{
	if (data->iItem < 0 || static_cast<size_t>(data->iItem) >= m_availableButtons.size())
	{
		return false;
	}

	const auto &entry = m_availableButtons[data->iItem];
	const auto *button = entry.button.get();

	StringCchCopy(data->pszText, data->cchText, button->GetText().c_str());

	data->tbButton = BuildNativeButtonStruct(entry.id, button);
	data->tbButton.iString = reinterpret_cast<INT_PTR>(data->pszText);

	return true;
}

void CustomizableToolbarView::OnReset()
{
	std::vector<std::pair<size_t, const ButtonEntry *>> pinned;
	for (const auto &entry : m_pinnedButtons)
	{
		auto index = SendMessage(GetHWND(), TB_COMMANDTOINDEX, entry.id, 0);
		if (index >= 0)
		{
			pinned.emplace_back(static_cast<size_t>(index), &entry);
		}
	}
	std::ranges::sort(pinned, {}, [](const auto &entry) { return entry.first; });

	SetItems(m_defaultItems);
	for (const auto &[index, entry] : pinned)
	{
		AddButton(entry->id, entry->button.get(), std::min(index, GetNumButtons()));
	}
}

void CustomizableToolbarView::OnButtonsChanged()
{
	NotifySizeRequirementsChanged();
}

void CustomizableToolbarView::ClearExistingButtons()
{
	for (size_t count = GetNumButtons(); count > 0; count--)
	{
		auto res = SendMessage(GetHWND(), TB_DELETEBUTTON, count - 1, 0);
		CHECK(res);
	}

	NotifySizeRequirementsChanged();
}

int CustomizableToolbarView::GetButtonId(const ToolbarButton *button) const
{
	auto itr = std::ranges::find(m_availableButtons, button,
		[](const auto &entry) { return entry.button.get(); });
	CHECK(itr != m_availableButtons.end());
	return itr->id;
}

ToolbarButton *CustomizableToolbarView::GetButtonById(int id) const
{
	auto itr = std::ranges::find(m_availableButtons, id, &ButtonEntry::id);
	if (itr != m_availableButtons.end())
	{
		return itr->button.get();
	}
	auto pinned = std::ranges::find(m_pinnedButtons, id, &ButtonEntry::id);
	CHECK(pinned != m_pinnedButtons.end());
	return pinned->button.get();
}
