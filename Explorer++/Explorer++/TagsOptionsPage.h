// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "OptionsPage.h"
#include "TagStore.h"

class AppController;

class TagsOptionsPage : public OptionsPage
{
public:
	TagsOptionsPage(HWND parent, const ResourceLoader *resourceLoader, Config *config,
		SettingChangedCallback callback, HWND tooltipWindow, TagStore *tags,
		const AppController *appController);
	void SaveSettings() override;

private:
	std::unique_ptr<ResizableDialogHelper> InitializeResizeDialogHelper() override;
	void InitializeControls() override;
	void OnCommand(WPARAM wParam, LPARAM lParam) override;
	INT_PTR DialogProcExtra(HWND dlg, UINT msg, WPARAM wParam, LPARAM lParam) override;

	void LoadDefinitions();
	int SelectedRow() const;
	void UpdateControls();
	void ReloadList(int selection);
	void AddTag();
	void RemoveTag();
	void ChooseTagColor();
	void UpdateTagName();
	void DrawRow(const DRAWITEMSTRUCT &draw) const;

	TagStore *const m_tags;
	const AppController *const m_appController;
	std::vector<FileTag> m_draft;
	boost::signals2::scoped_connection m_connection;
	bool m_loaded = false;
	bool m_updatingControls = false;
};
