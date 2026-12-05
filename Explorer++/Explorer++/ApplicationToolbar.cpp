// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "ApplicationToolbar.h"
#include "Application.h"
#include "ApplicationContextMenu.h"
#include "ApplicationExecutor.h"
#include "ApplicationHelper.h"
#include "ApplicationModel.h"
#include "ApplicationToolbarView.h"
#include "BrowserWindow.h"
#include "MainResource.h"
#include "MainToolbar.h"
#include "MainToolbarView.h"
#include "PopupMenuView.h"
#include "ResourceLoader.h"
#include "TestHelper.h"
#include "../Helper/DragDropHelper.h"

namespace Applications
{

using namespace ApplicationHelper;

class ApplicationToolbarButton : public ToolbarButton
{
public:
	ApplicationToolbarButton(const Application *application, MouseEventCallback clickedCallback,
		bool onMainToolbar = false) :
		ToolbarButton(clickedCallback),
		m_application(application),
		m_onMainToolbar(onMainToolbar)
	{
	}

	std::wstring GetText() const override
	{
		if (m_onMainToolbar || m_application->GetShowNameOnToolbar())
		{
			return m_application->GetName();
		}

		return {};
	}

	bool ShouldShowText() const override
	{
		return !m_onMainToolbar && m_application->GetShowNameOnToolbar();
	}

	std::wstring GetTooltipText() const override
	{
		return std::format(L"{}\n{}", m_application->GetName(), m_application->GetCommand());
	}

	std::optional<int> GetImageIndex() const override
	{
		return m_onMainToolbar ? m_mainIcon : std::optional<int>{ GetShellIconIndex() };
	}

	void UpdateMainIcon(MainToolbar *toolbar)
	{
		const auto shellIcon = GetShellIconIndex();
		m_mainIcon = toolbar->UpdatePinnedIcon(shellIcon, m_mainIcon);
	}

private:
	int GetShellIconIndex() const
	{
		if (const auto &icon = m_application->GetIconResource(); icon && !icon->path.empty())
		{
			const int index = Shell_GetCachedImageIndexW(icon->path.c_str(), icon->index, 0);
			if (index >= 0)
			{
				return index;
			}
		}

		if (auto icon = m_application->GetStockIcon())
		{
			SHSTOCKICONINFO info{ .cbSize = sizeof(SHSTOCKICONINFO) };
			if (SUCCEEDED(SHGetStockIconInfo(*icon, SHGSI_SYSICONINDEX, &info)))
			{
				return info.iSysImageIndex;
			}
		}

		ApplicationInfo applicationInfo = ParseCommandString(m_application->GetCommand());

		SHFILEINFO shfi;
		DWORD_PTR ret = SHGetFileInfo(applicationInfo.application.c_str(), 0, &shfi, sizeof(shfi),
			SHGFI_SYSICONINDEX);

		// Assign a generic icon if the file wasn't found.
		if (ret == 0)
		{
			return 0;
		}

		return shfi.iIcon;
	}

	const Application *m_application;
	const bool m_onMainToolbar;
	std::optional<int> m_mainIcon;
};

ApplicationToolbar::ApplicationToolbar(ApplicationToolbarView *view, ApplicationModel *model,
	ApplicationExecutor *applicationExecutor, BrowserWindow *browser,
	const AcceleratorManager *acceleratorManager, const ResourceLoader *resourceLoader) :
	ToolbarBase(view, browser, acceleratorManager),
	m_view(view),
	m_model(model),
	m_applicationExecutor(applicationExecutor),
	m_browser(browser),
	m_resourceLoader(resourceLoader)
{
	Initialize();
}

void ApplicationToolbar::Initialize()
{
	AddButtons();

	m_connections.push_back(m_model->AddItemAddedObserver(
		std::bind_front(&ApplicationToolbar::OnApplicationAdded, this)));
	m_connections.push_back(m_model->AddItemUpdatedObserver(
		std::bind_front(&ApplicationToolbar::OnApplicationUpdated, this)));
	m_connections.push_back(m_model->AddItemRemovedObserver(
		std::bind_front(&ApplicationToolbar::OnApplicationRemoved, this)));

	m_view->EnableDropTarget(this);
}

void ApplicationToolbar::EnablePinDropTargets(MainToolbarView *view, MainToolbar *toolbar,
	ViewBase *rebar)
{
	m_mainView = view;
	m_mainToolbar = toolbar;
	m_pinRebarWindow = rebar->GetHWND();
	view->EnableDropTarget(this);
	rebar->EnableDropTarget(this);

	std::vector<Application *> pinned;
	for (const auto &item : m_model->GetItems())
	{
		if (item->GetMainToolbarIndex())
		{
			pinned.push_back(item.get());
		}
	}
	std::ranges::stable_sort(pinned, {}, &Application::GetMainToolbarIndex);
	for (auto *item : pinned)
	{
		AddMainToolbarButton(item);
	}
}

void ApplicationToolbar::AddButtons()
{
	size_t index = 0;

	for (auto &application : m_model->GetItems())
	{
		if (!application->GetMainToolbarIndex())
		{
			AddButton(application.get(), index++);
		}
	}
}

void ApplicationToolbar::AddButton(Application *application, size_t index)
{
	auto button = std::make_unique<ApplicationToolbarButton>(application,
		std::bind_front(&ApplicationToolbar::OnButtonClicked, this, application));
	button->SetRightClickedCallback(
		std::bind_front(&ApplicationToolbar::OnButtonRightClicked, this, application));

	m_view->AddButton(std::move(button), index);
}

void ApplicationToolbar::AddMainToolbarButton(Application *application)
{
	auto button = std::make_unique<ApplicationToolbarButton>(application,
		std::bind_front(&ApplicationToolbar::OnButtonClicked, this, application), true);
	button->SetRightClickedCallback(
		std::bind_front(&ApplicationToolbar::OnButtonRightClicked, this, application));
	button->UpdateMainIcon(m_mainToolbar);
	auto *rawButton = button.get();
	m_mainView->AddPinnedButton(std::move(button),
		static_cast<size_t>(*application->GetMainToolbarIndex()));
	m_mainButtons.emplace(application, rawButton);
}

size_t ApplicationToolbar::GetApplicationsViewIndex(size_t modelIndex) const
{
	const auto &items = m_model->GetItems();
	size_t viewIndex = 0;
	for (size_t i = 0; i < modelIndex; ++i)
	{
		if (!items[i]->GetMainToolbarIndex())
		{
			++viewIndex;
		}
	}
	return viewIndex;
}

void ApplicationToolbar::OnApplicationAdded(Application *application, size_t index)
{
	if (application->GetMainToolbarIndex())
	{
		if (m_mainToolbar)
		{
			AddMainToolbarButton(application);
		}
	}
	else
	{
		AddButton(application, GetApplicationsViewIndex(index));
	}
}

void ApplicationToolbar::OnApplicationUpdated(Application *application)
{
	// The ApplicationToolbarButton class holds a pointer to the associated Application (so there's
	// no need to update it). Only the view needs to be updated.
	if (auto button = m_mainButtons.find(application); button != m_mainButtons.end())
	{
		button->second->UpdateMainIcon(m_mainToolbar);
		m_mainView->UpdateButton(button->second);
		return;
	}

	auto index = GetApplicationsViewIndex(m_model->GetItemIndex(application));
	m_view->UpdateButton(m_view->GetButtonAtIndex(index));
}

void ApplicationToolbar::OnApplicationRemoved(const Application *application, size_t oldIndex)
{
	if (auto button = m_mainButtons.find(application); button != m_mainButtons.end())
	{
		if (auto imageIndex = button->second->GetImageIndex())
		{
			m_mainToolbar->ReleasePinnedIcon(*imageIndex);
		}
		m_mainView->RemovePinnedButton(button->second);
		m_mainButtons.erase(button);
		return;
	}

	m_view->RemoveButton(m_view->GetButtonAtIndex(GetApplicationsViewIndex(oldIndex)));
}

void ApplicationToolbar::SaveMainToolbarPositions() const
{
	if (!m_mainView || m_mainButtons.empty())
	{
		return;
	}

	const auto items = m_mainView->GetItems();
	for (const auto &application : m_model->GetItems())
	{
		const auto button = m_mainButtons.find(application.get());
		if (button == m_mainButtons.end())
		{
			continue;
		}

		auto position = std::ranges::find_if(items, [button](const auto &item)
			{ return item.IsButton() && item.GetButton() == button->second; });
		if (position != items.end())
		{
			application->SetMainToolbarIndex(static_cast<int>(position - items.begin()));
		}
	}
}

void ApplicationToolbar::OnButtonClicked(const Application *application, const MouseEvent &event)
{
	UNREFERENCED_PARAMETER(event);

	m_applicationExecutor->Execute(application);
}

void ApplicationToolbar::OnButtonRightClicked(Application *application, const MouseEvent &event)
{
	PopupMenuView popupMenu(m_view->GetHWND(), m_browser);
	ApplicationContextMenu menu(&popupMenu, m_acceleratorManager, m_model, application,
		m_applicationExecutor, m_browser, m_resourceLoader);
	popupMenu.Show(event.ptScreen);
}

DWORD ApplicationToolbar::DragEnter(IDataObject *dataObject, DWORD keyState, POINT pt, DWORD effect)
{
	UNREFERENCED_PARAMETER(keyState);

	DCHECK(!m_dragData);
	m_dragData = DragData(dataObject,
		std::make_unique<ApplicationDropper>(dataObject, effect, m_model, m_applicationExecutor));

	return OnDragOver(pt);
}

DWORD ApplicationToolbar::DragOver(DWORD keyState, POINT pt, DWORD effect)
{
	UNREFERENCED_PARAMETER(keyState);
	UNREFERENCED_PARAMETER(effect);

	return OnDragOver(pt);
}

void ApplicationToolbar::DragLeave()
{
	ResetDropState();
}

DWORD ApplicationToolbar::Drop(IDataObject *dataObject, DWORD keyState, POINT pt, DWORD effect)
{
	UNREFERENCED_PARAMETER(dataObject);
	UNREFERENCED_PARAMETER(keyState);
	UNREFERENCED_PARAMETER(effect);

	auto target = GetDropTarget(pt);
	DWORD finalEffect = target
		? GetDragData().GetApplicationDropper()->PerformDrop(*target)
		: DROPEFFECT_NONE;

	ResetDropState();

	if (finalEffect != DROPEFFECT_NONE && target->GetMainToolbarIndex())
	{
		SaveMainToolbarPositions();
	}

	return finalEffect;
}

std::optional<ApplicationDropper::DropTarget> ApplicationToolbar::GetDropTarget(const POINT &pt)
{
	const HWND window = WindowFromPoint(pt);
	if (m_mainView && window && (window == m_mainView->GetHWND() || window == m_pinRebarWindow))
	{
		auto position = m_mainView->GetItems().size();
		if (window == m_mainView->GetHWND())
		{
			const auto location = m_mainView->GetDropLocation(pt);
			position = location.index;
			if (location.onItem)
			{
				POINT local = pt;
				ScreenToClient(window, &local);
				RECT bounds{};
				if (SendMessage(window, TB_GETITEMRECT, position, reinterpret_cast<LPARAM>(&bounds))
					&& local.x >= bounds.left + (bounds.right - bounds.left) / 2)
				{
					++position;
				}
			}
		}
		return ApplicationDropper::DropTarget::CreateForDropAtIndex(m_model->GetItems().size(),
			static_cast<int>(position));
	}

	const HWND appToolbar = m_view->GetHWND();
	RECT bounds{};
	if (!IsWindowVisible(appToolbar) || !GetWindowRect(appToolbar, &bounds)
		|| !PtInRect(&bounds, pt))
	{
		return std::nullopt;
	}

	const auto dropLocation = m_view->GetDropLocation(pt);
	const auto &items = m_model->GetItems();
	size_t viewIndex = 0;
	for (size_t index = 0; index < items.size(); ++index)
	{
		if (!items[index]->GetMainToolbarIndex() && viewIndex++ == dropLocation.index)
		{
			return dropLocation.onItem
				? ApplicationDropper::DropTarget::CreateForDropOnApplication(items[index].get())
				: ApplicationDropper::DropTarget::CreateForDropAtIndex(index);
		}
	}
	return ApplicationDropper::DropTarget::CreateForDropAtIndex(items.size());
}

DWORD ApplicationToolbar::OnDragOver(POINT pt)
{
	auto &dragData = GetDragData();

	auto dropTarget = GetDropTarget(pt);
	auto targetEffect = dropTarget ? dragData.GetApplicationDropper()->GetDropEffect(*dropTarget)
								   : DROPEFFECT_NONE;
	if (m_mainView)
	{
		if (targetEffect != DROPEFFECT_NONE && dropTarget->GetMainToolbarIndex())
		{
			m_mainView->ShowInsertMark(static_cast<size_t>(*dropTarget->GetMainToolbarIndex()));
		}
		else
		{
			m_mainView->RemoveInsertMark();
		}
	}

	if (targetEffect != DROPEFFECT_NONE && dropTarget->GetApplication())
	{
		auto applicationInfo =
			ApplicationHelper::ParseCommandString(dropTarget->GetApplication()->GetCommand());

		auto openWithTemplate =
			m_resourceLoader->LoadString(IDS_APPLICATION_TOOLBAR_DRAG_OPEN_WITH);
		SetDropDescription(dragData.GetDataObject(), DROPIMAGE_COPY, openWithTemplate,
			applicationInfo.application);
	}
	else if (targetEffect != DROPEFFECT_NONE)
	{
		SetDropDescription(dragData.GetDataObject(), DROPIMAGE_LINK, L"Pin to toolbar", L"");
	}
	else
	{
		ClearDropDescription(dragData.GetDataObject());
	}

	return targetEffect;
}

void ApplicationToolbar::ResetDropState()
{
	ClearDropDescription(GetDragData().GetDataObject());
	if (m_mainView)
	{
		m_mainView->RemoveInsertMark();
	}

	m_dragData.reset();
}

const ApplicationToolbar::DragData &ApplicationToolbar::GetDragData() const
{
	CHECK(m_dragData);
	return *m_dragData;
}

DWORD ApplicationToolbar::SimulateDropForTest(IDataObject *dataObject, DWORD keyState, POINT pt,
	DWORD effect)
{
	CHECK(IsInTest());

	DragEnter(dataObject, keyState, pt, effect);
	return Drop(dataObject, keyState, pt, effect);
}

}
