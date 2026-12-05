// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include <boost/signals2.hpp>
#include <shellapi.h>
#include <optional>
#include <string>

namespace Applications
{

class Application
{
public:
	struct IconResource
	{
		std::wstring path;
		int index;
		bool operator==(const IconResource &) const = default;
	};

	using UpdatedSignal = boost::signals2::signal<void(Application *application)>;

	Application(const std::wstring &name, const std::wstring &command,
		bool showNameOnToolbar = true);

	std::wstring GetName() const;
	void SetName(const std::wstring &name);
	std::wstring GetCommand() const;
	void SetCommand(const std::wstring &command);
	bool GetShowNameOnToolbar() const;
	void SetShowNameOnToolbar(bool showNameOnToolbar);
	std::optional<SHSTOCKICONID> GetStockIcon() const;
	void SetStockIcon(std::optional<SHSTOCKICONID> stockIcon);
	const std::optional<IconResource> &GetIconResource() const;
	void SetIconResource(IconResource resource);
	std::optional<int> GetMainToolbarIndex() const;
	void SetMainToolbarIndex(int index);

	boost::signals2::connection AddUpdatedObserver(const UpdatedSignal::slot_type &observer);

private:
	std::wstring m_name;
	std::wstring m_command;
	bool m_showNameOnToolbar;
	std::optional<SHSTOCKICONID> m_stockIcon;
	std::optional<IconResource> m_iconResource;
	std::optional<int> m_mainToolbarIndex;

	UpdatedSignal m_updatedSignal;
};

}
