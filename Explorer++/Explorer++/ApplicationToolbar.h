// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include "ApplicationDropper.h"
#include "ToolbarBase.h"
#include "ToolbarViewBase.h"
#include "../Helper/DropTargetDelegate.h"
#include <boost/signals2.hpp>
#include <wil/com.h>
#include <unordered_map>
#include <vector>

class BrowserWindow;
class MainToolbar;
class MainToolbarView;
struct MouseEvent;
class ResourceLoader;
class ViewBase;

namespace Applications
{

class Application;
class ApplicationExecutor;
class ApplicationModel;
class ApplicationToolbarView;
class ApplicationToolbarButton;

class ApplicationToolbar : public ToolbarBase, private DropTargetDelegate
{
public:
	ApplicationToolbar(ApplicationToolbarView *view, ApplicationModel *model,
		ApplicationExecutor *applicationExecutor, BrowserWindow *browser,
		const AcceleratorManager *acceleratorManager, const ResourceLoader *resourceLoader);

	ApplicationToolbar(const ApplicationToolbar &) = delete;
	ApplicationToolbar(ApplicationToolbar &&) = delete;
	ApplicationToolbar &operator=(const ApplicationToolbar &) = delete;
	ApplicationToolbar &operator=(ApplicationToolbar &&) = delete;

	void EnablePinDropTargets(MainToolbarView *view, MainToolbar *toolbar, ViewBase *rebar);
	void SaveMainToolbarPositions() const;
	DWORD SimulateDropForTest(IDataObject *dataObject, DWORD keyState, POINT pt, DWORD effect);

private:
	class DragData
	{
	public:
		DragData(IDataObject *dataObject, std::unique_ptr<ApplicationDropper> applicationDropper) :
			m_dataObject(dataObject),
			m_applicationDropper(std::move(applicationDropper))
		{
		}

		IDataObject *GetDataObject() const
		{
			return m_dataObject.get();
		}

		ApplicationDropper *GetApplicationDropper() const
		{
			return m_applicationDropper.get();
		}

	private:
		wil::com_ptr_nothrow<IDataObject> m_dataObject;
		std::unique_ptr<ApplicationDropper> m_applicationDropper;
	};

	void Initialize();

	void AddButtons();
	void AddButton(Application *application, size_t index);
	void AddMainToolbarButton(Application *application);
	size_t GetApplicationsViewIndex(size_t modelIndex) const;

	void OnApplicationAdded(Application *application, size_t index);
	void OnApplicationUpdated(Application *application);
	void OnApplicationRemoved(const Application *application, size_t oldIndex);

	void OnButtonClicked(const Application *application, const MouseEvent &event);
	void OnButtonRightClicked(Application *application, const MouseEvent &event);

	// DropTargetDelegate
	DWORD DragEnter(IDataObject *dataObject, DWORD keyState, POINT pt, DWORD effect) override;
	DWORD DragOver(DWORD keyState, POINT pt, DWORD effect) override;
	void DragLeave() override;
	DWORD Drop(IDataObject *dataObject, DWORD keyState, POINT pt, DWORD effect) override;

	std::optional<ApplicationDropper::DropTarget> GetDropTarget(const POINT &pt);
	DWORD OnDragOver(POINT pt);
	void ResetDropState();
	const DragData &GetDragData() const;

	ApplicationToolbarView *const m_view;
	ApplicationModel *m_model;
	ApplicationExecutor *const m_applicationExecutor;
	BrowserWindow *const m_browser;
	const ResourceLoader *const m_resourceLoader;

	std::vector<boost::signals2::scoped_connection> m_connections;

	// Drag and drop
	MainToolbarView *m_mainView = nullptr;
	MainToolbar *m_mainToolbar = nullptr;
	HWND m_pinRebarWindow = nullptr;
	std::unordered_map<const Application *, ApplicationToolbarButton *> m_mainButtons;
	std::optional<DragData> m_dragData;
};

}
