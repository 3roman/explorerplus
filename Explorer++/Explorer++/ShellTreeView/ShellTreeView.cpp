// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

/*
 * Wraps a treeview control. Specifically handles
 * adding directories to it and selecting directories.
 * Each non-network drive in the system is also
 * monitored for changes.
 *
 * Notes:
 *  - All items are sorted alphabetically, except for:
 *     - Items on the desktop
 *     - Items in My Computer
 */

#include "stdafx.h"
#include "ShellTreeView.h"
#include "AppServices.h"
#include "Bookmarks/BookmarkHelper.h"
#include "Bookmarks/BookmarkTree.h"
#include "Bookmarks/UI/BookmarkContextMenu.h"
#include "BrowserPane.h"
#include "BrowserView.h"
#include "BrowserWindow.h"
#include "ClipboardOperations.h"
#include "Config.h"
#include "DialogHelper.h"
#include "DirectoryOperationsHelper.h"
#include "FileOperations.h"
#include "Icon.h"
#include "LabelEditHandler.h"
#include "MainResource.h"
#include "PlatformContext.h"
#include "PopupMenuView.h"
#include "ResourceLoader.h"
#include "Runtime.h"
#include "FileProgressSink.h"
#include "ShellBrowser/NavigateParams.h"
#include "ShellBrowser/NavigationEvents.h"
#include "ShellBrowser/ShellBrowserImpl.h"
#include "ShellBrowser/ShellNavigationController.h"
#include "ShellItemContextMenuHelper.h"
#include "ShellTreeNode.h"
#include "SystemFontHelper.h"
#include "TabBar.h"
#include "TabEvents.h"
#include "../Helper/CachedIcons.h"
#include "../Helper/ClipboardStore.h"
#include "../Helper/ClipboardWatcher.h"
#include "../Helper/Controls.h"
#include "../Helper/DpiCompatibility.h"
#include "../Helper/DragDropHelper.h"
#include "../Helper/FileActionHandler.h"
#include "../Helper/Helper.h"
#include "../Helper/ImageHelper.h"
#include "../Helper/MenuHelper.h"
#include "../Helper/ScopedRedrawDisabler.h"
#include "../Helper/ShellHelper.h"
#include <wil/common.h>
#include <Shlwapi.h>
#include <propkey.h>
#include <windowsx.h>

namespace
{
bool FolderPathsEqual(const wchar_t *first, const wchar_t *second)
{
	return CompareStringOrdinal(first, -1, second, -1, TRUE) == CSTR_EQUAL;
}

bool IsPathWithin(const std::filesystem::path &path, const std::filesystem::path &parent)
{
	auto part = path.begin();
	for (const auto &parentPart : parent)
	{
		if (part == path.end() || !FolderPathsEqual(part->c_str(), parentPart.c_str()))
		{
			return false;
		}
		++part;
	}
	return true;
}

bool IsLocalPath(const std::filesystem::path &path)
{
	if (!path.is_absolute() || path.native().starts_with(L"\\\\"))
	{
		return false;
	}
	const auto driveType = GetDriveType(path.root_path().c_str());
	return driveType != DRIVE_UNKNOWN && driveType != DRIVE_NO_ROOT_DIR && driveType != DRIVE_REMOTE;
}

std::vector<std::filesystem::path> GetOneDriveRoots()
{
	std::vector<std::filesystem::path> roots;
	for (const auto *name : { L"OneDriveCommercial", L"OneDrive", L"OneDriveConsumer" })
	{
		auto value = GetExpandedEnvironmentVariable(name);
		if (!value)
		{
			continue;
		}

		auto path = std::filesystem::path(*value).lexically_normal();
		if (!path.has_filename())
		{
			path = path.parent_path();
		}
		std::error_code error;
		if (path.is_absolute() && std::filesystem::is_directory(path, error)
			&& std::ranges::none_of(roots, [&](const auto &root)
				{ return FolderPathsEqual(root.c_str(), path.c_str()); }))
		{
			roots.push_back(std::move(path));
		}
	}
	return roots;
}

std::vector<unique_pidl_absolute> GetLocalComputerFolders(
	const std::vector<std::filesystem::path> &oneDriveRoots)
{
	std::vector<unique_pidl_absolute> folders;
	for (const auto *id : { &FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads })
	{
		for (DWORD mode : { DWORD{ 0 }, DWORD{ KF_FLAG_DEFAULT_PATH } })
		{
			wil::unique_cotaskmem_string knownPath;
			if (FAILED(SHGetKnownFolderPath(*id, mode | KF_FLAG_DONT_VERIFY, nullptr, &knownPath))
				|| !knownPath)
			{
				continue;
			}

			auto path = std::filesystem::path(knownPath.get()).lexically_normal();
			std::error_code error;
			if (!IsLocalPath(path) || std::ranges::any_of(oneDriveRoots,
					[&](const auto &root) { return IsPathWithin(path, root); })
				|| !std::filesystem::is_directory(path, error))
			{
				continue;
			}

			unique_pidl_absolute pidl;
			if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, wil::out_param(pidl), 0, nullptr)))
			{
				const bool duplicate = std::ranges::any_of(folders,
					[&](const auto &folder) { return !!ArePidlsEquivalent(folder.get(), pidl.get()); });
				if (!duplicate)
				{
					folders.push_back(std::move(pidl));
				}
				break;
			}
		}
	}
	return folders;
}

}

ShellTreeView *ShellTreeView::Create(HWND parent, BrowserWindow *browser, AppServices *appServices)
{
	return new ShellTreeView(parent, browser, appServices);
}

ShellTreeView::ShellTreeView(HWND parent, BrowserWindow *browser, AppServices *appServices) :
	m_hTreeView(CreateTreeView(parent)),
	m_browser(browser),
	m_appServices(appServices),
	m_dropTargetRegistration(m_hTreeView, this),
	m_config(appServices->GetConfig()),
	m_clipboardStore(appServices->GetPlatformContext()->GetClipboardStore()),
	m_commandTarget(browser->GetCommandTargetManager(), this),
	m_fontSetter(m_hTreeView, appServices->GetConfig(), GetDefaultSystemFontForDefaultDpi()),
	m_iconThreadPool(1, std::bind(CoInitializeEx, nullptr, COINIT_APARTMENTTHREADED),
		CoUninitialize),
	m_iconResultIDCounter(0),
	m_subfoldersThreadPool(1, std::bind(CoInitializeEx, nullptr, COINIT_APARTMENTTHREADED),
		CoUninitialize),
	m_subfoldersResultIDCounter(0),
	m_cachedIcons(appServices->GetCachedIcons()),
	m_dropExpandItem(nullptr)
{
	TreeView_SetExtendedStyle(m_hTreeView, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
	TreeView_SetItemHeight(m_hTreeView,
		DpiCompatibility::GetInstance().ScaleValue(m_hTreeView, 22));

	m_windowSubclasses.push_back(std::make_unique<WindowSubclass>(m_hTreeView,
		std::bind_front(&ShellTreeView::TreeViewProc, this)));
	m_windowSubclasses.push_back(std::make_unique<WindowSubclass>(parent,
		std::bind_front(&ShellTreeView::ParentWndProc, this)));

	InitializeImageList();

	m_bShowHidden = TRUE;

	AddRootItems();

	m_connections.push_back(m_browser->AddLifecycleStateChangedObserver(
		[this](BrowserWindow::LifecycleState updatedState)
		{
			if (updatedState != BrowserWindow::LifecycleState::Main)
			{
				return;
			}

			// Updating the treeview selection is relatively expensive, so it's not done at all
			// during startup. Therefore, the selection will be set a single time, once the
			// application initialization is complete and all tabs have been restored.
			UpdateSelection();
		}));

	m_connections.push_back(m_config->synchronizeTreeview.addObserver(
		std::bind(&ShellTreeView::UpdateSelection, this)));

	m_connections.push_back(
		m_config->showFolders.addObserver(std::bind(&ShellTreeView::UpdateSelection, this)));

	m_connections.push_back(appServices->GetNavigationEvents()->AddCommittedObserver(
		std::bind(&ShellTreeView::UpdateSelection, this),
		NavigationEventScope::ForActiveShellBrowser(*m_browser)));

	// When manually selecting an item in the treeview, a navigation will be initiated. It's
	// possible that navigation may fail, in which case, the selection will be reset by this
	// observer.
	m_connections.push_back(appServices->GetNavigationEvents()->AddFailedObserver(
		std::bind(&ShellTreeView::UpdateSelection, this),
		NavigationEventScope::ForActiveShellBrowser(*m_browser)));

	m_connections.push_back(appServices->GetNavigationEvents()->AddCancelledObserver(
		std::bind(&ShellTreeView::UpdateSelection, this),
		NavigationEventScope::ForActiveShellBrowser(*m_browser)));

	m_connections.push_back(appServices->GetTabEvents()->AddSelectedObserver(
		std::bind(&ShellTreeView::UpdateSelection, this), TabEventScope::ForBrowser(*m_browser)));

	m_connections.push_back(appServices->GetClipboardWatcher()->AddClipboardUpdatedObserver(
		std::bind_front(&ShellTreeView::OnClipboardUpdate, this)));

	m_connections.push_back(m_cutCopiedItemManager.cutItemChangedSignal.AddObserver(
		std::bind_front(&ShellTreeView::OnCutItemChanged, this)));
	m_connections.push_back(m_config->showBookmarksInTreeView.addObserver(
		[this](bool) { RebuildBookmarks(); }));
	auto *bookmarks = m_appServices->GetBookmarkTree();
	m_connections.push_back(bookmarks->bookmarkItemAddedSignal.AddObserver(
		[this](BookmarkItem &, size_t) { RebuildBookmarks(); }));
	m_connections.push_back(bookmarks->bookmarkItemUpdatedSignal.AddObserver(
		[this](BookmarkItem &, BookmarkItem::PropertyType) { RebuildBookmarks(); }));
	m_connections.push_back(bookmarks->bookmarkItemMovedSignal.AddObserver(
		[this](BookmarkItem *, const BookmarkItem *, size_t, const BookmarkItem *, size_t)
		{ RebuildBookmarks(); }));
	m_connections.push_back(bookmarks->bookmarkItemPreRemovalSignal.AddObserver(
		[this](BookmarkItem &item)
		{
			item.VisitRecursively(
				[this](BookmarkItem *child)
				{ std::erase(m_config->expandedFavoriteFolders, child->GetGUID()); });
		}));
	m_connections.push_back(bookmarks->bookmarkItemRemovedSignal.AddObserver(
		[this](const std::wstring &) { RebuildBookmarks(); }));
	UpdateSelection();
}

ShellTreeView::~ShellTreeView()
{
	auto *clipboardDataObject = m_cutCopiedItemManager.GetCutCopiedClipboardDataObject();

	if (clipboardDataObject && m_clipboardStore->IsDataObjectCurrent(clipboardDataObject))
	{
		m_clipboardStore->FlushDataObject();
	}

	m_iconThreadPool.clear_queue();
}

HWND ShellTreeView::CreateTreeView(HWND parent)
{
	return ::CreateTreeView(parent,
		WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_SHOWSELALWAYS | TVS_HASBUTTONS | TVS_EDITLABELS
			| TVS_HASLINES | TVS_LINESATROOT | TVS_TRACKSELECT);
}

HWND ShellTreeView::GetHWND() const
{
	return m_hTreeView;
}

LRESULT ShellTreeView::TreeViewProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_SETFOCUS:
		m_commandTarget.TargetFocused();
		break;

	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
	{
		TVHITTESTINFO hitTestInfo{};
		hitTestInfo.pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		TreeView_HitTest(m_hTreeView, &hitTestInfo);
		if (!hitTestInfo.hItem
			|| !(hitTestInfo.flags & (TVHT_ONITEMICON | TVHT_ONITEMLABEL)))
		{
			break;
		}

		auto bookmark = m_bookmarkItems.find(hitTestInfo.hItem);
		if (!WI_IsFlagSet(wParam, MK_SHIFT))
		{
			if (msg == WM_LBUTTONDOWN && bookmark != m_bookmarkItems.end()
				&& bookmark->second->IsFolder()
				&& !bookmark->second->GetLocation().empty()
				&& hitTestInfo.hItem == TreeView_GetSelection(m_hTreeView))
			{
				BookmarkHelper::OpenBookmarkLocation(bookmark->second,
					OpenFolderDisposition::CurrentTab, m_browser);
				return 0;
			}
			break;
		}

		if (bookmark != m_bookmarkItems.end() && bookmark->second->GetLocation().empty())
		{
			break;
		}

		// Handle this before the tree changes selection and navigates the current tab.
		if (msg == WM_LBUTTONDOWN)
		{
			if (bookmark != m_bookmarkItems.end())
			{
				BookmarkHelper::OpenBookmarkLocation(bookmark->second,
					OpenFolderDisposition::ForegroundTab, m_browser);
			}
			else
			{
				auto pidl = GetNodePidl(hitTestInfo.hItem);
				m_browser->OpenItem(pidl.get(), OpenFolderDisposition::ForegroundTab);
			}
		}
		return 0;
	}

	case WM_MBUTTONDOWN:
	{
		POINT pt;
		POINTSTOPOINT(pt, MAKEPOINTS(lParam));
		OnMiddleButtonDown(&pt);
	}
	break;

	case WM_MBUTTONUP:
	{
		POINT pt;
		POINTSTOPOINT(pt, MAKEPOINTS(lParam));
		OnMiddleButtonUp(&pt, static_cast<UINT>(wParam));
	}
	break;

	case WM_APP_ICON_RESULT_READY:
		ProcessIconResult(static_cast<int>(wParam));
		break;

	case WM_APP_SUBFOLDERS_RESULT_READY:
		ProcessSubfoldersResult(static_cast<int>(wParam));
		break;

	case WM_NCDESTROY:
	{
		// Keep the image list alive through the native control's destruction.
		auto treeIcons = std::move(m_treeIcons);
		delete this;
		return DefSubclassProc(hwnd, msg, wParam, lParam);
	}
	}

	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT ShellTreeView::ParentWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg)
	{
	// WM_CONTEXTMENU will be sent to the treeview window procedure when pressing Shift + F10 or
	// VK_APPS. However, when right-clicking, the WM_CONTEXTMENU message will be sent to the parent.
	// Since WM_CONTEXTMENU messages are sent to the parent if they're not handled, it's easiest to
	// simply handle WM_CONTEXTMENU here, which will cover all three ways in which it can be
	// triggered.
	case WM_CONTEXTMENU:
		if (reinterpret_cast<HWND>(wParam) == m_hTreeView)
		{
			OnShowContextMenu({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
			return 0;
		}
		break;

	case WM_NOTIFY:
		if (reinterpret_cast<LPNMHDR>(lParam)->hwndFrom == m_hTreeView)
		{
			switch (reinterpret_cast<LPNMHDR>(lParam)->code)
			{
			case TVN_BEGINDRAG:
			{
				auto *pnmTreeView = reinterpret_cast<NMTREEVIEW *>(lParam);
				if (!IsBookmarkItem(pnmTreeView->itemNew.hItem))
				{
					OnBeginDrag(reinterpret_cast<ShellTreeNode *>(pnmTreeView->itemNew.lParam));
				}
			}
			break;

			case TVN_BEGINRDRAG:
			{
				auto *pnmTreeView = reinterpret_cast<NMTREEVIEW *>(lParam);
				if (!IsBookmarkItem(pnmTreeView->itemNew.hItem))
				{
					OnBeginDrag(reinterpret_cast<ShellTreeNode *>(pnmTreeView->itemNew.lParam));
				}
			}
			break;

			case TVN_GETDISPINFO:
				OnGetDisplayInfo(reinterpret_cast<NMTVDISPINFO *>(lParam));
				break;

			case TVN_ITEMEXPANDING:
				OnItemExpanding(reinterpret_cast<NMTREEVIEW *>(lParam));
				break;

			case TVN_ITEMEXPANDED:
				OnItemExpanded(reinterpret_cast<NMTREEVIEW *>(lParam));
				break;

			case TVN_KEYDOWN:
				return OnKeyDown(reinterpret_cast<NMTVKEYDOWN *>(lParam));

			case TVN_BEGINLABELEDIT:
				if (IsBookmarkItem(reinterpret_cast<NMTVDISPINFO *>(lParam)->item.hItem))
				{
					return true;
				}
				return OnBeginLabelEdit(reinterpret_cast<NMTVDISPINFO *>(lParam));

			case TVN_ENDLABELEDIT:
				if (IsBookmarkItem(reinterpret_cast<NMTVDISPINFO *>(lParam)->item.hItem))
				{
					return false;
				}
				return OnEndLabelEdit(reinterpret_cast<NMTVDISPINFO *>(lParam));

			case TVN_SELCHANGED:
				OnSelectionChanged(reinterpret_cast<NMTREEVIEW *>(lParam));
				break;
			}
		}
		break;
	}

	return DefSubclassProc(hwnd, uMsg, wParam, lParam);
}

void ShellTreeView::AddRootItems()
{
	RebuildBookmarks();

	AddOneDriveRootItems();
	AddShellNamespaceRootItem();

	// This will ensure that the treeview always has a selected item.
	m_rebuildingBookmarks = true;
	TreeView_SelectItem(m_hTreeView, TreeView_GetRoot(m_hTreeView));
	m_rebuildingBookmarks = false;
}

bool ShellTreeView::IsBookmarkItem(HTREEITEM item) const
{
	return m_bookmarkItems.contains(item);
}

void ShellTreeView::RebuildBookmarks()
{
	m_rebuildingBookmarks = true;
	if (m_bookmarksRootItem)
	{
		m_bookmarkItems.clear();
		TreeView_DeleteItem(m_hTreeView, m_bookmarksRootItem);
		m_bookmarksRootItem = nullptr;
	}

	if (m_config->showBookmarksInTreeView.get())
	{
		auto *bookmarksMenu = m_appServices->GetBookmarkTree()->GetBookmarksMenuFolder();
		std::wstring title =
			m_appServices->GetResourceLoader()->LoadString(IDS_FOLDERS_FAVORITES_ROOT);
		TVINSERTSTRUCT insert = {};
		insert.hParent = TVI_ROOT;
		insert.hInsertAfter = TVI_FIRST;
		insert.item.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_CHILDREN;
		insert.item.pszText = title.data();
		insert.item.iImage = m_favoritesIcon;
		insert.item.iSelectedImage = m_favoritesIcon;
		insert.item.cChildren = !bookmarksMenu->GetChildren().empty();
		m_bookmarksRootItem = TreeView_InsertItem(m_hTreeView, &insert);
		m_bookmarkItems.emplace(m_bookmarksRootItem, bookmarksMenu);
		AddBookmarkChildren(m_bookmarksRootItem, bookmarksMenu);
		if (m_config->favoritesTreeExpanded)
		{
			TreeView_Expand(m_hTreeView, m_bookmarksRootItem, TVE_EXPAND);
		}
	}
	m_rebuildingBookmarks = false;
}

void ShellTreeView::AddBookmarkChildren(HTREEITEM parent, const BookmarkItem *folder)
{
	for (const auto &child : folder->GetChildren())
	{
		TVINSERTSTRUCT insert = {};
		insert.hParent = parent;
		insert.hInsertAfter = TVI_LAST;
		insert.item.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_CHILDREN;
		insert.item.pszText = const_cast<LPWSTR>(child->GetName().c_str());
		insert.item.iImage = m_folderIcon;
		insert.item.iSelectedImage = m_folderIcon;
		insert.item.cChildren = child->IsFolder() && !child->GetChildren().empty();
		auto item = TreeView_InsertItem(m_hTreeView, &insert);
		m_bookmarkItems.emplace(item, child.get());
		if (child->IsFolder())
		{
			AddBookmarkChildren(item, child.get());
			const auto &expanded = m_config->expandedFavoriteFolders;
			if (!child->GetChildren().empty()
				&& std::ranges::find(expanded, child->GetGUID()) != expanded.end())
			{
				TreeView_Expand(m_hTreeView, item, TVE_EXPAND);
			}
		}
	}
}

void ShellTreeView::OnBookmarkItemExpanded(const NMTREEVIEW *nmtv)
{
	if (m_rebuildingBookmarks)
	{
		return;
	}

	auto bookmark = m_bookmarkItems.find(nmtv->itemNew.hItem);
	if (bookmark == m_bookmarkItems.end() || !bookmark->second->IsFolder())
	{
		return;
	}

	bool expanded = WI_IsFlagSet(nmtv->itemNew.state, TVIS_EXPANDED);
	if (nmtv->itemNew.hItem == m_bookmarksRootItem)
	{
		m_config->favoritesTreeExpanded = expanded;
		return;
	}

	auto &folders = m_config->expandedFavoriteFolders;
	const auto &guid = bookmark->second->GetGUID();
	if (!expanded)
	{
		std::erase(folders, guid);
	}
	else if (std::ranges::find(folders, guid) == folders.end())
	{
		folders.push_back(guid);
	}
}

void ShellTreeView::OnItemExpanded(const NMTREEVIEW *nmtv)
{
	if (m_rebuildingBookmarks)
	{
		return;
	}

	auto item = nmtv->itemNew.hItem;
	if (IsBookmarkItem(item))
	{
		OnBookmarkItemExpanded(nmtv);
		return;
	}

	const bool expanded = WI_IsFlagSet(nmtv->itemNew.state, TVIS_EXPANDED);
	if (item == m_shellRootItem)
	{
		m_config->computerTreeExpanded = expanded;
	}
	else if (auto key = GetExpansionKey(item); !key.empty())
	{
		auto &folders = m_config->expandedTreeFolders;
		if (!expanded)
		{
			std::erase(folders, key);
		}
		else if (std::ranges::find(folders, key) == folders.end())
		{
			folders.push_back(std::move(key));
		}
	}

	if (expanded && !m_config->expandedTreeFolders.empty())
	{
		const int id = GetNodeFromTreeViewItem(item)->GetId();
		m_appServices->GetRuntime()->GetUiThreadExecutor()->post(
			[self = m_weakPtrFactory.GetWeakPtr(), item, id]
			{
				if (self)
				{
					self->RestoreChildExpansions(item, id);
				}
			});
	}
}

std::wstring ShellTreeView::GetExpansionKey(HTREEITEM item) const
{
	// Use the displayed ancestry, keeping aliases in different branches independent without
	// resolving their Shell paths again.
	std::vector<std::wstring> labels;
	for (; item && item != m_shellRootItem; item = TreeView_GetParent(m_hTreeView, item))
	{
		wchar_t label[MAX_PATH]{};
		TVITEM info{};
		info.mask = TVIF_TEXT;
		info.hItem = item;
		info.pszText = label;
		info.cchTextMax = static_cast<int>(std::size(label));
		if (!TreeView_GetItem(m_hTreeView, &info))
		{
			return {};
		}
		labels.emplace_back(label);
	}

	std::wstring key;
	for (auto it = labels.rbegin(); it != labels.rend(); ++it)
	{
		key += std::to_wstring(it->size()) + L":" + *it;
	}
	return key;
}

void ShellTreeView::RestoreChildExpansions(HTREEITEM parent, int nodeId)
{
	TVITEM info{};
	info.mask = TVIF_PARAM | TVIF_STATE;
	info.hItem = parent;
	info.stateMask = TVIS_EXPANDED;
	if (!TreeView_GetItem(m_hTreeView, &info) || !WI_IsFlagSet(info.state, TVIS_EXPANDED)
		|| !info.lParam || reinterpret_cast<const ShellTreeNode *>(info.lParam)->GetId() != nodeId)
	{
		return;
	}

	const auto &folders = m_config->expandedTreeFolders;
	const auto parentKey = GetExpansionKey(parent);
	for (auto child = TreeView_GetChild(m_hTreeView, parent); child;
		child = TreeView_GetNextSibling(m_hTreeView, child))
	{
		const auto childKey = GetExpansionKey(child);
		if (childKey.size() > parentKey.size()
			&& std::ranges::find(folders, childKey) != folders.end())
		{
			TreeView_Expand(m_hTreeView, child, TVE_EXPAND);
		}
	}
}

void ShellTreeView::AddOneDriveRootItems()
{
	m_oneDriveRoots = GetOneDriveRoots();
	auto insertAfter = m_bookmarksRootItem ? m_bookmarksRootItem : TVI_FIRST;
	for (const auto &path : m_oneDriveRoots)
	{
		unique_pidl_absolute pidl;
		if (FAILED(SHParseDisplayName(path.c_str(), nullptr, wil::out_param(pidl), 0, nullptr)))
		{
			continue;
		}
		auto item = AddItem(nullptr, pidl.get(), insertAfter, false,
			GetOneDriveTreeIcon(pidl.get()));
		if (!item)
		{
			continue;
		}
		insertAfter = item;
		const auto key = GetExpansionKey(item);
		if (std::ranges::find(m_config->expandedTreeFolders, key)
			!= m_config->expandedTreeFolders.end())
		{
			TreeView_Expand(m_hTreeView, item, TVE_EXPAND);
		}
	}
}

void ShellTreeView::AddShellNamespaceRootItem()
{
	unique_pidl_absolute computerPidl;
	if (SUCCEEDED(SHGetKnownFolderIDList(FOLDERID_ComputerFolder, 0, nullptr,
			wil::out_param(computerPidl))))
	{
		m_computerRootItem = AddItem(nullptr, computerPidl.get());
		assert(m_computerRootItem);
		m_shellRootItem = m_computerRootItem;
	}
	else
	{
		auto rootPidl = GetRootPidl();
		m_shellRootItem = AddItem(nullptr, rootPidl.Raw());
	}

	// Let the window paint before expanding paths that may require Shell or network access.
	m_appServices->GetRuntime()->GetUiThreadExecutor()->post([self = m_weakPtrFactory.GetWeakPtr()]
	{
		if (self && self->m_shellRootItem && self->m_config->computerTreeExpanded)
		{
			TreeView_Expand(self->m_hTreeView, self->m_shellRootItem, TVE_EXPAND);
		}
	});
}

void ShellTreeView::InitializeImageList()
{
	FAIL_FAST_IF_FAILED(SHGetImageList(SHIL_SYSSMALL, IID_PPV_ARGS(&m_systemIcons)));
	int width = 0;
	int height = 0;
	FAIL_FAST_IF_FAILED(m_systemIcons->GetIconSize(&width, &height));
	m_treeIcons.reset(ImageList_Create(width, height, ILC_COLOR32 | ILC_MASK, 0, 16));
	CHECK(m_treeIcons);

	auto star = m_appServices->GetResourceLoader()->LoadBitmap(Icon::Bookmarks, width, height);
	m_favoritesIcon = ImageHelper::AddBitmapToImageList(m_treeIcons.get(), star.get());

	int systemFolderIcon = 0;
	FAIL_FAST_IF_FAILED(GetDefaultFolderIconIndex(systemFolderIcon));
	auto folderIcon = GetTreeIconIndex(systemFolderIcon);
	CHECK(folderIcon);
	m_folderIcon = *folderIcon;

	TreeView_SetImageList(m_hTreeView, m_treeIcons.get(), TVSIL_NORMAL);
}

std::optional<int> ShellTreeView::GetTreeIconIndex(int systemIconIndex)
{
	if (auto existing = m_treeIconIndices.find(systemIconIndex);
		existing != m_treeIconIndices.end())
	{
		return existing->second;
	}

	wil::unique_hicon icon;
	if (FAILED(m_systemIcons->GetIcon(systemIconIndex, ILD_NORMAL, &icon)))
	{
		return std::nullopt;
	}

	int index = ImageList_AddIcon(m_treeIcons.get(), icon.get());
	if (index < 0)
	{
		return std::nullopt;
	}

	m_treeIconIndices.emplace(systemIconIndex, index);
	return index;
}

std::optional<int> ShellTreeView::GetOneDriveTreeIcon(PCIDLIST_ABSOLUTE pidl)
{
	if (m_oneDriveIcon)
	{
		return m_oneDriveIcon;
	}

	auto useShellIcon = [this](PCIDLIST_ABSOLUTE iconPidl)
	{
		SHFILEINFO icon = {};
		if (SHGetFileInfo(reinterpret_cast<LPCTSTR>(iconPidl), 0, &icon, sizeof(icon),
				SHGFI_PIDL | SHGFI_SYSICONINDEX | SHGFI_SMALLICON))
		{
			auto index = GetTreeIconIndex(icon.iIcon);
			if (index && *index != m_folderIcon)
			{
				m_oneDriveIcon = index;
			}
		}
		return m_oneDriveIcon.has_value();
	};

	if (useShellIcon(pidl))
	{
		return m_oneDriveIcon;
	}

	unique_pidl_absolute knownPidl;
	if (SUCCEEDED(SHGetKnownFolderIDList(FOLDERID_SkyDrive, KF_FLAG_DONT_VERIFY, nullptr,
			wil::out_param(knownPidl))) && knownPidl && useShellIcon(knownPidl.get()))
	{
		return m_oneDriveIcon;
	}

	const struct
	{
		const wchar_t *environmentVariable;
		const wchar_t *relativePath;
	} installs[] = { { L"LOCALAPPDATA", L"Microsoft\\OneDrive\\OneDrive.exe" },
		{ L"ProgramFiles", L"Microsoft OneDrive\\OneDrive.exe" },
		{ L"ProgramFiles(x86)", L"Microsoft OneDrive\\OneDrive.exe" } };
	for (const auto &install : installs)
	{
		auto base = GetExpandedEnvironmentVariable(install.environmentVariable);
		if (!base || base->empty())
		{
			continue;
		}

		auto path = std::filesystem::path(*base) / install.relativePath;
		wil::unique_hicon icon;
		if (path.is_absolute() && ExtractIconEx(path.c_str(), 0, nullptr, &icon, 1) == 1 && icon)
		{
			int index = ImageList_AddIcon(m_treeIcons.get(), icon.get());
			if (index >= 0)
			{
				m_oneDriveIcon = index;
				break;
			}
		}
	}

	return m_oneDriveIcon;
}

int ShellTreeView::GetTreeOverlayIndex(int overlayIndex)
{
	if (overlayIndex <= 0 || overlayIndex >= static_cast<int>(m_treeOverlays.size()))
	{
		return 0;
	}

	if (!m_treeOverlays.test(overlayIndex))
	{
		int systemIconIndex = 0;
		if (FAILED(m_systemIcons->GetOverlayImage(overlayIndex, &systemIconIndex)))
		{
			return 0;
		}

		auto icon = GetTreeIconIndex(systemIconIndex);
		if (!icon || !ImageList_SetOverlayImage(m_treeIcons.get(), *icon, overlayIndex))
		{
			return 0;
		}

		m_treeOverlays.set(overlayIndex);
	}

	return overlayIndex;
}

void ShellTreeView::OnGetDisplayInfo(NMTVDISPINFO *pnmtvdi)
{
	TVITEM *ptvItem = &pnmtvdi->item;

	if (WI_IsFlagSet(ptvItem->mask, TVIF_IMAGE))
	{
		const ShellTreeNode *node = reinterpret_cast<ShellTreeNode *>(ptvItem->lParam);
		auto cachedIconIndex = GetCachedIconIndex(node);

		auto icon = cachedIconIndex ? GetTreeIconIndex(*cachedIconIndex) : std::nullopt;
		ptvItem->iImage = icon.value_or(m_folderIcon);
		ptvItem->iSelectedImage = ptvItem->iImage;

		QueueIconTask(ptvItem->hItem);
	}

	if (WI_IsFlagSet(ptvItem->mask, TVIF_CHILDREN))
	{
		ptvItem->cChildren = 1;

		QueueSubfoldersTask(ptvItem->hItem);
	}

	ptvItem->mask |= TVIF_DI_SETITEM;
}

std::optional<int> ShellTreeView::GetCachedIconIndex(const ShellTreeNode *node)
{
	std::wstring filePath;
	HRESULT hr = GetDisplayName(node->GetFullPidl().get(), SHGDN_FORPARSING, filePath);

	if (FAILED(hr))
	{
		return std::nullopt;
	}

	return m_cachedIcons->MaybeGetIconIndex(filePath);
}

void ShellTreeView::QueueIconTask(HTREEITEM treeItem)
{
	ShellTreeNode *node = GetNodeFromTreeViewItem(treeItem);

	BasicItemInfo basicItemInfo;
	basicItemInfo.pidl = node->GetFullPidl();

	int iconResultID = m_iconResultIDCounter++;

	auto result = m_iconThreadPool.push(
		[this, iconResultID, nodeId = node->GetId(), treeItem, basicItemInfo](int id)
		{
			UNREFERENCED_PARAMETER(id);

			return FindIconAsync(m_hTreeView, iconResultID, nodeId, treeItem,
				basicItemInfo.pidl.get());
		});

	m_iconResults.insert({ iconResultID, std::move(result) });
}

std::optional<ShellTreeView::IconResult> ShellTreeView::FindIconAsync(HWND treeView,
	int iconResultId, int nodeId, HTREEITEM treeItem, PCIDLIST_ABSOLUTE pidl)
{
	SHFILEINFO shfi;
	DWORD_PTR res = SHGetFileInfo(reinterpret_cast<LPCTSTR>(pidl), 0, &shfi, sizeof(SHFILEINFO),
		SHGFI_PIDL | SHGFI_ICON | SHGFI_OVERLAYINDEX);

	if (res == 0)
	{
		return std::nullopt;
	}

	DestroyIcon(shfi.hIcon);

	PostMessage(treeView, WM_APP_ICON_RESULT_READY, iconResultId, 0);

	auto iconInfo = ExtractShellIconParts(shfi.iIcon);

	IconResult result;
	result.nodeId = nodeId;
	result.treeItem = treeItem;
	result.iconIndex = iconInfo.iconIndex;
	result.overlayIndex = iconInfo.overlayIndex;
	return result;
}

void ShellTreeView::ProcessIconResult(int iconResultId)
{
	auto iconResultsItr = m_iconResults.find(iconResultId);

	if (iconResultsItr == m_iconResults.end())
	{
		return;
	}

	auto cleanup =
		wil::scope_exit([this, iconResultsItr]() { m_iconResults.erase(iconResultsItr); });

	auto result = iconResultsItr->second.get();

	if (!result)
	{
		return;
	}

	auto *node = GetNodeById(result->nodeId);

	// The item may have been removed (e.g. if the associated folder was deleted, or the parent was
	// collapsed).
	if (!node)
	{
		return;
	}

	std::wstring filePath;
	HRESULT hr = GetDisplayName(node->GetFullPidl().get(), SHGDN_FORPARSING, filePath);

	if (SUCCEEDED(hr))
	{
		m_cachedIcons->AddOrUpdateIcon(filePath, result->iconIndex);
	}

	TVITEM tvItem;
	tvItem.mask = TVIF_HANDLE | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_STATE;
	tvItem.hItem = result->treeItem;
	tvItem.iImage = GetTreeIconIndex(result->iconIndex).value_or(m_folderIcon);
	tvItem.iSelectedImage = tvItem.iImage;
	tvItem.stateMask = TVIS_OVERLAYMASK;
	tvItem.state = INDEXTOOVERLAYMASK(GetTreeOverlayIndex(result->overlayIndex));
	TreeView_SetItem(m_hTreeView, &tvItem);
}

void ShellTreeView::QueueSubfoldersTask(HTREEITEM item)
{
	BasicItemInfo basicItemInfo;
	basicItemInfo.pidl = GetNodePidl(item);

	int subfoldersResultID = m_subfoldersResultIDCounter++;

	auto result = m_subfoldersThreadPool.push(
		[this, subfoldersResultID, item, basicItemInfo](int id)
		{
			UNREFERENCED_PARAMETER(id);

			return CheckSubfoldersAsync(m_hTreeView, subfoldersResultID, item,
				basicItemInfo.pidl.get());
		});

	m_subfoldersResults.insert({ subfoldersResultID, std::move(result) });
}

std::optional<ShellTreeView::SubfoldersResult> ShellTreeView::CheckSubfoldersAsync(HWND treeView,
	int subfoldersResultId, HTREEITEM item, PCIDLIST_ABSOLUTE pidl)
{
	wil::com_ptr_nothrow<IShellFolder> pShellFolder;
	PCITEMID_CHILD pidlRelative;
	HRESULT hr = SHBindToParent(pidl, IID_PPV_ARGS(&pShellFolder), &pidlRelative);

	if (FAILED(hr))
	{
		return std::nullopt;
	}

	ULONG attributes = SFGAO_HASSUBFOLDER;
	hr = pShellFolder->GetAttributesOf(1, &pidlRelative, &attributes);

	if (FAILED(hr))
	{
		return std::nullopt;
	}

	PostMessage(treeView, WM_APP_SUBFOLDERS_RESULT_READY, subfoldersResultId, 0);

	SubfoldersResult result;
	result.item = item;
	result.hasSubfolder = WI_IsFlagSet(attributes, SFGAO_HASSUBFOLDER);

	return result;
}

void ShellTreeView::ProcessSubfoldersResult(int subfoldersResultId)
{
	auto itr = m_subfoldersResults.find(subfoldersResultId);

	if (itr == m_subfoldersResults.end())
	{
		return;
	}

	auto cleanup = wil::scope_exit([this, itr]() { m_subfoldersResults.erase(itr); });

	auto result = itr->second.get();

	if (!result)
	{
		return;
	}

	if (result->hasSubfolder)
	{
		// By default it's assumed that an item has subfolders, so if it does
		// actually have subfolders, there's nothing else that needs to be done.
		return;
	}

	TVITEM tvItem;
	tvItem.mask = TVIF_HANDLE | TVIF_CHILDREN;
	tvItem.hItem = result->item;
	tvItem.cChildren = 0;
	TreeView_SetItem(m_hTreeView, &tvItem);
}

void ShellTreeView::OnSelectionChanged(const NMTREEVIEW *eventInfo)
{
	using namespace std::chrono_literals;

	if (m_rebuildingBookmarks
		|| m_browser->GetLifecycleState() != BrowserWindow::LifecycleState::Main)
	{
		// This class will select an item initially (to ensure that there's always a selected item).
		// That will take place before the application has finished initializing. That initial
		// selection doesn't need to be handled in any way - either the selection will be updated
		// when a navigation occurs (if the synchronize treeview option is enabled), or the
		// selection will remain on the initial item (if the synchronize treeview option is
		// disabled), until the user manually selects another item.
		return;
	}

	m_selectionChangedTimer.cancel();
	m_selectionChangedEventInfo.reset();

	if (eventInfo->action == TVC_BYKEYBOARD && m_config->treeViewDelayEnabled)
	{
		m_selectionChangedEventInfo = *eventInfo;

		// This makes it possible to navigate in the treeview using the keyboard, without triggering
		// a stream of navigations (in the case where a key is being held down and the selection is
		// continuously changing).
#pragma warning(push)
#pragma warning(                                                                                   \
	disable : 4244) // 'argument': conversion from '_Rep' to 'size_t', possible loss of data
		m_selectionChangedTimer = m_appServices->GetRuntime()->GetTimerQueue()->make_one_shot_timer(
			500ms, m_appServices->GetRuntime()->GetUiThreadExecutor(),
			std::bind_front(&ShellTreeView::OnSelectionChangedTimer, this));
#pragma warning(pop)
	}
	else
	{
		HandleSelectionChanged(eventInfo);
	}
}

void ShellTreeView::OnSelectionChangedTimer()
{
	CHECK(m_selectionChangedEventInfo);
	HandleSelectionChanged(&*m_selectionChangedEventInfo);
	m_selectionChangedEventInfo.reset();
}

void ShellTreeView::HandleSelectionChanged(const NMTREEVIEW *eventInfo)
{
	if (auto it = m_bookmarkItems.find(eventInfo->itemNew.hItem); it != m_bookmarkItems.end())
	{
		if (eventInfo->action != TVC_UNKNOWN)
		{
			BookmarkHelper::OpenBookmarkLocation(it->second, OpenFolderDisposition::CurrentTab,
				m_browser);
		}
		return;
	}
	auto *shellBrowser = GetSelectedShellBrowser();
	auto pidlDirectory = GetNodePidl(eventInfo->itemNew.hItem);

	if (pidlDirectory.get() == shellBrowser->GetDirectory())
	{
		return;
	}

	auto navigateParams = NavigateParams::Normal(pidlDirectory.get());
	shellBrowser->GetNavigationController()->Navigate(navigateParams);

	// The folder will only be expanded if the user explicitly selected it.
	if (m_config->treeViewAutoExpandSelected
		&& (eventInfo->action == TVC_BYMOUSE || eventInfo->action == TVC_BYKEYBOARD))
	{
		TreeView_Expand(m_hTreeView, eventInfo->itemNew.hItem, TVE_EXPAND);
	}
}

void ShellTreeView::OnItemExpanding(const NMTREEVIEW *nmtv)
{
	HTREEITEM parentItem = nmtv->itemNew.hItem;
	if (IsBookmarkItem(parentItem))
	{
		return;
	}

	if (nmtv->action == TVE_EXPAND)
	{
		ExpandDirectory(parentItem);
	}
	else
	{
		if (parentItem == m_shellRootItem)
		{
			m_config->computerTreeExpanded = false;
		}
		else if (auto key = GetExpansionKey(parentItem); !key.empty())
		{
			std::erase(m_config->expandedTreeFolders, key);
		}

		auto hSelection = TreeView_GetSelection(m_hTreeView);

		if (hSelection != nullptr)
		{
			HTREEITEM hItem = hSelection;

			do
			{
				hItem = TreeView_GetParent(m_hTreeView, hItem);
			} while (hItem != parentItem && hItem != nullptr);

			// If the currently selected item is below the item being
			// collapsed, the selection should be adjusted to the parent item.
			if (hItem == parentItem)
			{
				TreeView_SelectItem(m_hTreeView, parentItem);
			}
		}

		ShellTreeNode *parentNode = GetNodeFromTreeViewItem(parentItem);
		StopDirectoryMonitoringForNodeAndChildren(parentNode);
		parentNode->RemoveAllChildren();

		SendMessage(m_hTreeView, TVM_EXPAND, TVE_COLLAPSE | TVE_COLLAPSERESET,
			reinterpret_cast<LPARAM>(parentItem));
	}
}

LRESULT ShellTreeView::OnKeyDown(const NMTVKEYDOWN *keyDown)
{
	if (IsBookmarkItem(TreeView_GetSelection(m_hTreeView)))
	{
		return 0;
	}
	switch (keyDown->wVKey)
	{
	case 'C':
		if (IsKeyDown(VK_CONTROL) && !IsKeyDown(VK_SHIFT) && !IsKeyDown(VK_MENU))
		{
			CopySelectedItemToClipboard(ClipboardAction::Copy);
		}
		break;

	case 'X':
		if (IsKeyDown(VK_CONTROL) && !IsKeyDown(VK_SHIFT) && !IsKeyDown(VK_MENU))
		{
			CopySelectedItemToClipboard(ClipboardAction::Cut);
		}
		break;

	case 'V':
		if (IsKeyDown(VK_CONTROL) && !IsKeyDown(VK_SHIFT) && !IsKeyDown(VK_MENU))
		{
			Paste();
		}
		break;

	case VK_INSERT:
		if (IsKeyDown(VK_CONTROL) && !IsKeyDown(VK_SHIFT) && !IsKeyDown(VK_MENU))
		{
			CopySelectedItemToClipboard(ClipboardAction::Copy);
		}
		if (!IsKeyDown(VK_CONTROL) && IsKeyDown(VK_SHIFT) && !IsKeyDown(VK_MENU))
		{
			Paste();
		}
		break;

	case VK_DELETE:
		if (IsKeyDown(VK_SHIFT))
		{
			DeleteSelectedItem(true);
		}
		else
		{
			DeleteSelectedItem(false);
		}
		break;
	}

	if (IsKeyDown(VK_CONTROL))
	{
		return 1;
	}

	return 0;
}

/* Sorts items in the following order:
 - Virtual Items
 - Real Items
 - Drives

Each set is ordered alphabetically. */
int CALLBACK ShellTreeView::CompareItemsStub(LPARAM lParam1, LPARAM lParam2, LPARAM lParamSort)
{
	ShellTreeView *shellTreeView = nullptr;

	shellTreeView = (ShellTreeView *) lParamSort;

	return shellTreeView->CompareItems(lParam1, lParam2);
}

int CALLBACK ShellTreeView::CompareItems(LPARAM lParam1, LPARAM lParam2)
{
	TCHAR szTemp[MAX_PATH];

	const ShellTreeNode *node1 = reinterpret_cast<ShellTreeNode *>(lParam1);
	const ShellTreeNode *node2 = reinterpret_cast<ShellTreeNode *>(lParam2);

	auto pidl1 = node1->GetFullPidl();
	auto pidl2 = node2->GetFullPidl();

	std::wstring displayName1;
	GetDisplayName(pidl1.get(), SHGDN_FORPARSING, displayName1);

	std::wstring displayName2;
	GetDisplayName(pidl2.get(), SHGDN_FORPARSING, displayName2);

	if (PathIsRoot(displayName1.c_str()) && !PathIsRoot(displayName2.c_str()))
	{
		return 1;
	}
	else if (!PathIsRoot(displayName1.c_str()) && PathIsRoot(displayName2.c_str()))
	{
		return -1;
	}
	else if (PathIsRoot(displayName1.c_str()) && PathIsRoot(displayName2.c_str()))
	{
		return lstrcmpi(displayName1.c_str(), displayName2.c_str());
	}
	else
	{
		if (!SHGetPathFromIDList(pidl1.get(), szTemp) && SHGetPathFromIDList(pidl2.get(), szTemp))
		{
			return -1;
		}
		else if (SHGetPathFromIDList(pidl1.get(), szTemp)
			&& !SHGetPathFromIDList(pidl2.get(), szTemp))
		{
			return 1;
		}
		else
		{
			GetDisplayName(pidl1.get(), SHGDN_INFOLDER, displayName1);
			GetDisplayName(pidl2.get(), SHGDN_INFOLDER, displayName2);

			if (m_config->globalFolderSettings.useNaturalSortOrder)
			{
				return StrCmpLogicalW(displayName1.c_str(), displayName2.c_str());
			}
			else
			{
				return StrCmpIW(displayName1.c_str(), displayName2.c_str());
			}
		}
	}
}

HRESULT ShellTreeView::ExpandDirectory(HTREEITEM hParent)
{
	auto pidlDirectory = GetNodePidl(hParent);

	wil::com_ptr_nothrow<IShellFolder2> shellFolder2;
	HRESULT hr = SHBindToObject(nullptr, pidlDirectory.get(), nullptr, IID_PPV_ARGS(&shellFolder2));

	if (FAILED(hr))
	{
		return hr;
	}

	SHCONTF enumFlags = SHCONTF_FOLDERS;

	if (m_bShowHidden)
	{
		enumFlags |= SHCONTF_INCLUDEHIDDEN | SHCONTF_INCLUDESUPERHIDDEN;
	}

	wil::com_ptr_nothrow<IEnumIDList> pEnumIDList;
	hr = shellFolder2->EnumObjects(nullptr, enumFlags, &pEnumIDList);

	const bool isComputerRoot = hParent == m_computerRootItem;
	if (FAILED(hr) || (!pEnumIDList && !isComputerRoot))
	{
		return hr;
	}

	ScopedRedrawDisabler redrawDisabler(m_hTreeView);

	std::vector<unique_pidl_absolute> items;

	unique_pidl_child pidlItem;
	ULONG uFetched = 1;

	while (pEnumIDList && pEnumIDList->Next(1, wil::out_param(pidlItem), &uFetched) == S_OK
		&& uFetched == 1)
	{
		if (m_config->checkPinnedToNamespaceTreeProperty)
		{
			BOOL showItem = GetBooleanVariant(shellFolder2.get(), pidlItem.get(),
				&PKEY_IsPinnedToNameSpaceTree, TRUE);

			if (!showItem)
			{
				continue;
			}
		}

		if (m_config->globalFolderSettings.hideSystemFiles)
		{
			PCITEMID_CHILD child = pidlItem.get();
			SFGAOF attributes = SFGAO_SYSTEM;
			hr = shellFolder2->GetAttributesOf(1, &child, &attributes);

			if (FAILED(hr) || (WI_IsFlagSet(attributes, SFGAO_SYSTEM)))
			{
				continue;
			}
		}

		unique_pidl_absolute item(ILCombine(pidlDirectory.get(), pidlItem.get()));
		if (!item)
		{
			continue;
		}
		if (isComputerRoot)
		{
			wil::unique_cotaskmem_string childPath;
			if (FAILED(SHGetNameFromIDList(item.get(), SIGDN_FILESYSPATH, &childPath))
				|| !childPath)
			{
				continue;
			}
			const std::filesystem::path path(childPath.get());
			if (path != path.root_path() || !IsLocalPath(path))
			{
				continue;
			}
		}
		items.push_back(std::move(item));
	}

	for (const auto &item : items)
	{
		AddItem(hParent, item.get());
	}

	if (isComputerRoot)
	{
		for (const auto &folder : GetLocalComputerFolders(m_oneDriveRoots))
		{
			AddItem(hParent, folder.get(), TVI_LAST, true);
		}
	}

	SortChildren(hParent);

	ShellTreeNode *parentNode = GetNodeFromTreeViewItem(hParent);
	StartDirectoryMonitoringForNode(parentNode);

	return hr;
}

HTREEITEM ShellTreeView::AddItem(HTREEITEM parent, PCIDLIST_ABSOLUTE pidl, HTREEITEM insertAfter,
	bool absoluteChild, std::optional<int> customIcon)
{
	wil::com_ptr_nothrow<IShellItem2> shellItem;
	HRESULT hr = SHCreateItemFromIDList(pidl, IID_PPV_ARGS(&shellItem));

	if (FAILED(hr))
	{
		// It's not expected for the SHCreateItemFromIDList() call to fail, so it would be useful to
		// know if it does.
		DCHECK(false);
		return nullptr;
	}

	SFGAOF attributes = SFGAO_FOLDER;
	hr = shellItem->GetAttributes(attributes, &attributes);

	if (FAILED(hr))
	{
		DCHECK(false);
		return nullptr;
	}

	if (WI_IsFlagClear(attributes, SFGAO_FOLDER))
	{
		return nullptr;
	}

	ShellTreeNodeType nodeType = parent ? ShellTreeNodeType::Child : ShellTreeNodeType::Root;
	if (absoluteChild)
	{
		nodeType = ShellTreeNodeType::AbsoluteChild;
	}
	auto node = std::make_unique<ShellTreeNode>(nodeType, pidl, shellItem.get(), customIcon);

	wil::unique_cotaskmem_string displayName;
	hr = node->GetShellItem()->GetDisplayName(DISPLAY_NAME_TYPE, &displayName);

	if (FAILED(hr))
	{
		DCHECK(false);
		return nullptr;
	}

	if (parent == m_computerRootItem && !absoluteChild)
	{
		for (const wchar_t *hiddenName : { L"3D Objects", L"Music", L"Pictures", L"Videos" })
		{
			if (CompareStringOrdinal(displayName.get(), -1, hiddenName, -1, TRUE) == CSTR_EQUAL)
			{
				return nullptr;
			}
		}
	}

	auto *rawNode = node.get();

	if (parent)
	{
		auto *parentNode = GetNodeFromTreeViewItem(parent);
		parentNode->AddChild(std::move(node));
	}
	else
	{
		m_nodes.push_back(std::move(node));
	}

	TVITEMEX tvItem = {};
	tvItem.mask =
		TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_PARAM | TVIF_CHILDREN | TVIF_STATE;
	tvItem.pszText = displayName.get();
	tvItem.iImage = customIcon.value_or(I_IMAGECALLBACK);
	tvItem.iSelectedImage = tvItem.iImage;
	tvItem.lParam = reinterpret_cast<LPARAM>(rawNode);
	tvItem.cChildren = I_CHILDRENCALLBACK;
	tvItem.stateMask = TVIS_CUT;
	tvItem.state = TestItemAttributes(rawNode, SFGAO_HIDDEN) ? TVIS_CUT : 0;

	TVINSERTSTRUCT tvInsertData = {};
	tvInsertData.hInsertAfter = insertAfter;
	tvInsertData.hParent = parent;
	tvInsertData.itemex = tvItem;

	auto item = TreeView_InsertItem(m_hTreeView, &tvInsertData);
	CHECK(item);

	return item;
}

void ShellTreeView::SortChildren(HTREEITEM parent)
{
	TVSORTCB tvSort;
	tvSort.hParent = parent;
	tvSort.lpfnCompare = ShellTreeView::CompareItemsStub;
	tvSort.lParam = reinterpret_cast<LPARAM>(this);
	TreeView_SortChildrenCB(m_hTreeView, &tvSort, 0);
}

ShellTreeNode *ShellTreeView::GetSelectedNode() const
{
	auto selectedItem = TreeView_GetSelection(m_hTreeView);
	return GetNodeFromTreeViewItem(selectedItem);
}

unique_pidl_absolute ShellTreeView::GetSelectedNodePidl() const
{
	auto selectedItem = TreeView_GetSelection(m_hTreeView);
	return GetNodePidl(selectedItem);
}

unique_pidl_absolute ShellTreeView::GetNodePidl(HTREEITEM hTreeItem) const
{
	const ShellTreeNode *node = GetNodeFromTreeViewItem(hTreeItem);
	return node->GetFullPidl();
}

ShellTreeNode *ShellTreeView::GetNodeFromTreeViewItem(HTREEITEM item) const
{
	TVITEMEX tvItemEx;
	tvItemEx.mask = TVIF_HANDLE | TVIF_PARAM;
	tvItemEx.hItem = item;
	[[maybe_unused]] bool res = TreeView_GetItem(m_hTreeView, &tvItemEx);
	assert(res);

	return reinterpret_cast<ShellTreeNode *>(tvItemEx.lParam);
}

ShellTreeNode *ShellTreeView::GetNodeById(int id) const
{
	for (auto &rootNode : m_nodes)
	{
		auto *foundNode = GetNodeByIdRecursive(rootNode.get(), id);

		if (foundNode)
		{
			return foundNode;
		}
	}

	return nullptr;
}

ShellTreeNode *ShellTreeView::GetNodeByIdRecursive(ShellTreeNode *node, int id) const
{
	if (node->GetId() == id)
	{
		return node;
	}

	for (auto &childNode : node->GetChildren())
	{
		auto *foundNode = GetNodeByIdRecursive(childNode.get(), id);

		if (foundNode)
		{
			return foundNode;
		}
	}

	return nullptr;
}

HTREEITEM ShellTreeView::LocateItem(PCIDLIST_ABSOLUTE pidlDirectory)
{
	return LocateItemInternal(pidlDirectory, FALSE);
}

HTREEITEM ShellTreeView::LocateExistingItem(PCIDLIST_ABSOLUTE pidlDirectory)
{
	return LocateItemInternal(pidlDirectory, TRUE);
}

HTREEITEM ShellTreeView::LocateItemInternal(PCIDLIST_ABSOLUTE pidlDirectory,
	BOOL bOnlyLocateExistingItem)
{
	auto findItem = [&](auto &&findSibling, HTREEITEM item) -> HTREEITEM
	{
		for (; item; item = TreeView_GetNextSibling(m_hTreeView, item))
		{
			if (IsBookmarkItem(item))
			{
				continue;
			}

			auto currentPidl = GetNodePidl(item);
			if (ArePidlsEquivalent(currentPidl.get(), pidlDirectory))
			{
				return item;
			}

			// This PC can contain known folders whose actual paths are outside its namespace.
			if (item != m_computerRootItem
				&& !ILIsParent(currentPidl.get(), pidlDirectory, FALSE))
			{
				continue;
			}

			auto child = TreeView_GetChild(m_hTreeView, item);
			if (!child && !bOnlyLocateExistingItem)
			{
				TreeView_Expand(m_hTreeView, item, TVE_EXPAND);
				child = TreeView_GetChild(m_hTreeView, item);
			}

			if (auto found = findSibling(findSibling, child))
			{
				return found;
			}
		}

		return nullptr;
	};

	return findItem(findItem, TreeView_GetRoot(m_hTreeView));
}

void ShellTreeView::OnMiddleButtonDown(const POINT *pt)
{
	TVHITTESTINFO hitTestInfo;
	hitTestInfo.pt = *pt;

	TreeView_HitTest(m_hTreeView, &hitTestInfo);

	if (hitTestInfo.flags != LVHT_NOWHERE)
	{
		m_middleButtonItem = hitTestInfo.hItem;
	}
	else
	{
		m_middleButtonItem = nullptr;
	}
}

void ShellTreeView::OnMiddleButtonUp(const POINT *pt, UINT keysDown)
{
	TVHITTESTINFO hitTestInfo;
	hitTestInfo.pt = *pt;

	TreeView_HitTest(m_hTreeView, &hitTestInfo);

	if (hitTestInfo.flags == LVHT_NOWHERE)
	{
		return;
	}

	// Only open an item if it was the one on which the middle mouse button was initially clicked
	// on.
	if (hitTestInfo.hItem != m_middleButtonItem)
	{
		return;
	}
	if (auto it = m_bookmarkItems.find(hitTestInfo.hItem); it != m_bookmarkItems.end())
	{
		if (it->second->IsBookmark())
		{
			m_browser->OpenItem(it->second->GetLocation(),
				DetermineOpenDisposition(true, WI_IsFlagSet(keysDown, MK_CONTROL),
					WI_IsFlagSet(keysDown, MK_SHIFT)));
		}
		return;
	}

	auto pidl = GetNodePidl(hitTestInfo.hItem);
	m_browser->OpenItem(pidl.get(),
		DetermineOpenDisposition(true, WI_IsFlagSet(keysDown, MK_CONTROL),
			WI_IsFlagSet(keysDown, MK_SHIFT)));
}

void ShellTreeView::SetShowHidden(BOOL bShowHidden)
{
	m_bShowHidden = bShowHidden;
}

void ShellTreeView::OnBeginDrag(const ShellTreeNode *node)
{
	auto pidl = node->GetFullPidl();

	StartDragForShellItems({ pidl.get() });
}

void ShellTreeView::StartRenamingSelectedItem()
{
	auto selectedItem = TreeView_GetSelection(m_hTreeView);
	TreeView_EditLabel(m_hTreeView, selectedItem);
}

void ShellTreeView::StartRenamingItem(PCIDLIST_ABSOLUTE pidl)
{
	auto item = LocateExistingItem(pidl);

	if (!item)
	{
		return;
	}

	TreeView_EditLabel(m_hTreeView, item);
}

void ShellTreeView::ShowPropertiesForSelectedItem() const
{
	auto pidlDirectory = GetSelectedNodePidl();
	ShowMultipleFileProperties(pidlDirectory.get(), {}, m_hTreeView);
}

void ShellTreeView::DeleteSelectedItem(bool permanent)
{
	HTREEITEM item = TreeView_GetSelection(m_hTreeView);
	auto pidl = GetNodePidl(item);

	if (pidl)
	{
		DeleteShellItemsWithFeedback(m_appServices->GetFileActionHandler(), m_hTreeView, { pidl.get() },
			permanent);
	}
}

bool ShellTreeView::OnBeginLabelEdit(const NMTVDISPINFO *dispInfo)
{
	const auto *node = GetNodeFromTreeViewItem(dispInfo->item.hItem);

	SFGAOF attributes = SFGAO_CANRENAME;
	HRESULT hr = node->GetShellItem()->GetAttributes(attributes, &attributes);

	if (FAILED(hr) || (SUCCEEDED(hr) && WI_IsFlagClear(attributes, SFGAO_CANRENAME)))
	{
		return true;
	}

	wil::unique_cotaskmem_string editingName;
	hr = node->GetShellItem()->GetDisplayName(SIGDN_PARENTRELATIVEEDITING, &editingName);

	if (FAILED(hr))
	{
		return false;
	}

	HWND editControl = TreeView_GetEditControl(m_hTreeView);
	SetWindowText(editControl, editingName.get());

	LabelEditHandler::CreateForMainWindow(editControl, m_appServices->GetAcceleratorManager(),
		false);

	return false;
}

bool ShellTreeView::OnEndLabelEdit(const NMTVDISPINFO *dispInfo)
{
	// If label editing was canceled or no text was entered, simply notify the control to revert to
	// the previous text.
	if (!dispInfo->item.pszText || lstrlen(dispInfo->item.pszText) == 0)
	{
		return false;
	}

	const auto *node = GetNodeFromTreeViewItem(dispInfo->item.hItem);

	// This needs to be copied here, as the call to SHBindToParent() below will return the pidl of
	// the child item. That pidl points to a location within the full pidl, so it's important that
	// the full pidl isn't freed.
	auto currentPidl = node->GetFullPidl();

	wil::com_ptr_nothrow<IShellFolder> parent;
	PCITEMID_CHILD child;
	HRESULT hr = SHBindToParent(currentPidl.get(), IID_PPV_ARGS(&parent), &child);

	if (FAILED(hr))
	{
		return false;
	}

	unique_pidl_child newChild;
	hr = parent->SetNameOf(m_hTreeView, child, dispInfo->item.pszText, SHGDN_INFOLDER,
		wil::out_param(newChild));

	if (FAILED(hr))
	{
		ShowFileOperationError(m_hTreeView, L"Cannot rename", hr);
		return false;
	}
	if (hr == S_FALSE || !newChild)
	{
		return false;
	}

	unique_pidl_absolute pidlParent;
	hr = SHGetIDListFromObject(parent.get(), wil::out_param(pidlParent));

	if (FAILED(hr))
	{
		return false;
	}

	unique_pidl_absolute pidlNew(ILCombine(pidlParent.get(), newChild.get()));
	OnItemUpdated(node->GetFullPidl().get(), pidlNew.get());

	// There's no need to keep the updated text, as it will have been replaced in the call to
	// OnItemRenamed().
	return false;
}

void ShellTreeView::OnShowContextMenu(const POINT &ptScreen)
{
	HTREEITEM targetItem;
	POINT finalPoint;
	bool highlightTargetItem = false;

	if (ptScreen.x == -1 && ptScreen.y == -1)
	{
		HTREEITEM selection = TreeView_GetSelection(m_hTreeView);

		RECT itemRect;
		TreeView_GetItemRect(m_hTreeView, selection, &itemRect, TRUE);

		finalPoint = { itemRect.left, itemRect.top + (itemRect.bottom - itemRect.top) / 2 };
		ClientToScreen(m_hTreeView, &finalPoint);

		targetItem = selection;
	}
	else
	{
		POINT ptClient = ptScreen;
		ScreenToClient(m_hTreeView, &ptClient);

		TVHITTESTINFO hitTestInfo = {};
		hitTestInfo.pt = ptClient;
		auto item = TreeView_HitTest(m_hTreeView, &hitTestInfo);

		if (!item)
		{
			return;
		}

		finalPoint = ptScreen;
		targetItem = item;
		highlightTargetItem = true;
	}

	if (auto bookmark = m_bookmarkItems.find(targetItem); bookmark != m_bookmarkItems.end())
	{
		auto *bookmarkTree = m_appServices->GetBookmarkTree();
		auto *item = bookmarkTree->MaybeGetBookmarkItemById(bookmark->second->GetGUID());
		if (!item)
		{
			return;
		}

		PopupMenuView popupMenu(m_hTreeView, m_browser);
		BookmarkContextMenu contextMenu(&popupMenu, m_appServices->GetAcceleratorManager(),
			bookmarkTree, { item }, m_appServices->GetResourceLoader(), m_browser,
			m_appServices->GetPlatformContext());
		popupMenu.Show(finalPoint);
		return;
	}

	if (highlightTargetItem)
	{
		TreeView_SetItemState(m_hTreeView, targetItem, TVIS_DROPHILITED, TVIS_DROPHILITED);
	}

	ShellItemContextMenu::Flags flags = ShellItemContextMenu::Flags::Rename;

	if (IsKeyDown(VK_SHIFT))
	{
		WI_SetFlag(flags, ShellItemContextMenu::Flags::ExtendedVerbs);
	}

	auto pidl = GetNodePidl(targetItem);
	ShowShellContextMenuForItem(pidl.get(), m_hTreeView, finalPoint, flags, m_browser,
		m_appServices->GetAcceleratorManager(), m_appServices->GetResourceLoader(),
		std::bind_front(&ShellTreeView::MaybeHandleShellMenuItem, this));

	if (highlightTargetItem)
	{
		TreeView_SetItemState(m_hTreeView, targetItem, 0, TVIS_DROPHILITED);
	}
}

bool ShellTreeView::MaybeHandleShellMenuItem(const PidlAbsolute &directory,
	const std::vector<PidlChild> &items, const std::wstring &verb)
{
	// The context menu should only ever be shown for a single item in the treeview.
	CHECK_EQ(items.size(), 1u);

	auto pidlComplete = directory + items[0];

	if (verb == L"rename")
	{
		StartRenamingItem(pidlComplete.Raw());

		return true;
	}
	else if (verb == L"copy")
	{
		CopyItemToClipboard(pidlComplete.Raw(), ClipboardAction::Copy);

		return true;
	}
	else if (verb == L"cut")
	{
		CopyItemToClipboard(pidlComplete.Raw(), ClipboardAction::Cut);

		return true;
	}

	return false;
}

bool ShellTreeView::IsCommandEnabled(int command) const
{
	if (IsBookmarkItem(TreeView_GetSelection(m_hTreeView)))
	{
		return false;
	}
	switch (command)
	{
	case IDM_FILE_COPYITEMPATH:
	case IDM_FILE_COPYUNIVERSALFILEPATHS:
		// There should always be a selected item, meaning it should always be possible to copy the
		// item's path.
		return true;

	case IDM_FILE_SETFILEATTRIBUTES:
		return DialogHelper::CanShowSetFileAttributesDialogForItems(
			{ GetSelectedNodePidl().get() });

	case IDM_FILE_DELETE:
	case IDM_FILE_DELETEPERMANENTLY:
		return TestItemAttributes(GetSelectedNode(), SFGAO_CANDELETE);

	case IDM_FILE_RENAME:
		return TestItemAttributes(GetSelectedNode(), SFGAO_CANRENAME);

	case IDM_FILE_PROPERTIES:
		return TestItemAttributes(GetSelectedNode(), SFGAO_HASPROPSHEET);

	case IDM_EDIT_MOVETOFOLDER:
	case IDM_EDIT_CUT:
		return TestItemAttributes(GetSelectedNode(), SFGAO_CANMOVE);

	case IDM_EDIT_COPYTOFOLDER:
	case IDM_EDIT_COPY:
		return TestItemAttributes(GetSelectedNode(), SFGAO_CANCOPY);

	case IDM_EDIT_PASTE:
		return CanPasteInDirectory(m_clipboardStore, GetSelectedNodePidl().get(),
			PasteType::Normal);

	case IDM_EDIT_PASTESHORTCUT:
		return CanPasteInDirectory(m_clipboardStore, GetSelectedNodePidl().get(),
			PasteType::Shortcut);

	case IDM_EDIT_PASTEHARDLINK:
	case IDM_EDIT_PASTE_SYMBOLIC_LINK:
		return ClipboardOperations::CanPasteLinkInDirectory(m_clipboardStore,
			GetSelectedNodePidl().get());
	}

	return false;
}

void ShellTreeView::ExecuteCommand(int command)
{
	if (IsBookmarkItem(TreeView_GetSelection(m_hTreeView)))
	{
		return;
	}
	switch (command)
	{
	case IDM_FILE_COPYITEMPATH:
		CopySelectedItemPath(PathType::Parsing);
		break;

	case IDM_FILE_COPYUNIVERSALFILEPATHS:
		CopySelectedItemPath(PathType::UniversalPath);
		break;

	case IDM_FILE_SETFILEATTRIBUTES:
		SetFileAttributesForSelectedItem();
		break;

	case IDM_FILE_DELETE:
		DeleteSelectedItem(false);
		break;

	case IDM_FILE_DELETEPERMANENTLY:
		DeleteSelectedItem(true);
		break;

	case IDM_FILE_RENAME:
		StartRenamingSelectedItem();
		break;

	case IDM_FILE_PROPERTIES:
		ShowPropertiesForSelectedItem();
		break;

	case IDM_EDIT_CUT:
		CopySelectedItemToClipboard(ClipboardAction::Cut);
		break;

	case IDM_EDIT_COPY:
		CopySelectedItemToClipboard(ClipboardAction::Copy);
		break;

	case IDM_EDIT_PASTE:
		Paste();
		break;

	case IDM_EDIT_PASTESHORTCUT:
		PasteShortcut();
		break;

	case IDM_EDIT_PASTEHARDLINK:
		PasteHardLinks();
		break;

	case IDM_EDIT_PASTE_SYMBOLIC_LINK:
		PasteSymLinks();
		break;

	case IDM_EDIT_MOVETOFOLDER:
		CopySelectedItemToFolder(TransferAction::Move);
		break;

	case IDM_EDIT_COPYTOFOLDER:
		CopySelectedItemToFolder(TransferAction::Copy);
		break;
	}
}

void ShellTreeView::CopySelectedItemPath(PathType pathType) const
{
	auto pidl = GetSelectedNodePidl();
	CopyItemPathsToClipboard(m_clipboardStore, { pidl.get() }, pathType);
}

void ShellTreeView::SetFileAttributesForSelectedItem()
{
	auto pidl = GetSelectedNodePidl();
	DialogHelper::MaybeShowSetFileAttributesDialog(m_appServices->GetResourceLoader(),
		m_browser->GetView()->GetHWND(), { { pidl.get() } });
}

void ShellTreeView::CopySelectedItemToFolder(TransferAction action)
{
	auto pidl = GetSelectedNodePidl();
	std::vector<PCIDLIST_ABSOLUTE> rawPidls = { pidl.get() };
	Epp::FileOperations::CopyFilesToFolder(m_hTreeView, rawPidls, action,
		m_appServices->GetResourceLoader());
}

void ShellTreeView::UpdateSelection()
{
	if (m_browser->GetLifecycleState() != BrowserWindow::LifecycleState::Main
		|| !m_config->synchronizeTreeview.get() || !m_config->showFolders.get())
	{
		return;
	}

	auto *selectedShellBrowser = GetSelectedShellBrowser();

	// When locating a folder in the treeview, each of the parent folders has to be enumerated. UNC
	// paths are contained within the Network folder and that folder can take a significant amount
	// of time to enumerate (e.g. 30 seconds).
	// Therefore, locating a UNC path can take a non-trivial amount of time, as the Network folder
	// will have to be enumerated first. As that work is all done on the main thread, the
	// application will hang while the enumeration completes, something that's especially noticeable
	// on startup.
	// Note that mapped drives don't have that specific issue, as they're contained within the This
	// PC folder. However, there is still the general problem that each parent folder has to be
	// enumerated and all the work is done on the main thread.
	if (PathIsUNC(selectedShellBrowser->GetDirectoryPath().c_str()))
	{
		return;
	}

	HTREEITEM item = LocateItem(selectedShellBrowser->GetDirectory().Raw());

	if (!item)
	{
		return;
	}

	TreeView_SelectItem(m_hTreeView, item);
}

void ShellTreeView::CopySelectedItemToClipboard(ClipboardAction action)
{
	HTREEITEM item = TreeView_GetSelection(m_hTreeView);
	CopyItemToClipboard(item, action);
}

void ShellTreeView::CopyItemToClipboard(PCIDLIST_ABSOLUTE pidl, ClipboardAction action)
{
	auto item = LocateExistingItem(pidl);

	if (!item)
	{
		return;
	}

	CopyItemToClipboard(item, action);
}

void ShellTreeView::CopyItemToClipboard(HTREEITEM treeItem, ClipboardAction action)
{
	auto *node = GetNodeFromTreeViewItem(treeItem);
	auto pidl = node->GetFullPidl();
	std::vector<PidlAbsolute> items = { pidl.get() };

	wil::com_ptr_nothrow<IDataObject> clipboardDataObject;
	HRESULT hr;

	if (action == ClipboardAction::Copy)
	{
		hr = CopyFiles(m_clipboardStore, items, &clipboardDataObject);

		if (SUCCEEDED(hr))
		{
			m_cutCopiedItemManager.SetCopiedItem(clipboardDataObject.get());
		}
	}
	else
	{
		hr = CutFiles(m_clipboardStore, items, &clipboardDataObject);

		if (SUCCEEDED(hr))
		{
			m_cutCopiedItemManager.SetCutItem(treeItem, clipboardDataObject.get());
		}
	}
}

void ShellTreeView::Paste()
{
	auto *selectedNode = GetNodeFromTreeViewItem(TreeView_GetSelection(m_hTreeView));
	auto selectedItemPidl = selectedNode->GetFullPidl();

	auto getWindowCallback = [weakSelf = m_weakPtrFactory.GetWeakPtr()]
	{
		return weakSelf ? weakSelf->m_browser->GetView()->GetHWND() : nullptr;
	};

	auto serviceProvider = winrt::make_self<ServiceProvider>();
	ClipboardOperations::Paste(m_clipboardStore, selectedItemPidl.get(), getWindowCallback,
		serviceProvider.get(), m_appServices->GetRuntime(), m_appServices->GetResourceLoader());
}

void ShellTreeView::PasteShortcut()
{
	auto *selectedNode = GetNodeFromTreeViewItem(TreeView_GetSelection(m_hTreeView));
	ExecuteActionFromContextMenu(selectedNode->GetFullPidl().get(), {}, m_hTreeView, L"pastelink",
		0, nullptr);
}

void ShellTreeView::PasteHardLinks()
{
	ClipboardOperations::PasteHardLinks(m_clipboardStore, GetSelectedNodePidl().get());
}

void ShellTreeView::PasteSymLinks()
{
	ClipboardOperations::PasteSymLinks(m_clipboardStore, GetSelectedNodePidl().get());
}

void ShellTreeView::OnClipboardUpdate()
{
	auto *clipboardDataObject = m_cutCopiedItemManager.GetCutCopiedClipboardDataObject();

	if (clipboardDataObject && !m_clipboardStore->IsDataObjectCurrent(clipboardDataObject))
	{
		m_cutCopiedItemManager.ClearCutCopiedItem();
	}
}

void ShellTreeView::OnCutItemChanged(HTREEITEM previousCutItem, HTREEITEM newCutItem)
{
	if (previousCutItem)
	{
		UpdateItemState(previousCutItem, TVIS_CUT, ShouldGhostItem(previousCutItem) ? TVIS_CUT : 0);
	}

	if (newCutItem)
	{
		UpdateItemState(newCutItem, TVIS_CUT, ShouldGhostItem(newCutItem) ? TVIS_CUT : 0);
	}
}

bool ShellTreeView::ShouldGhostItem(HTREEITEM item)
{
	auto *node = GetNodeFromTreeViewItem(item);

	if (TestItemAttributes(node, SFGAO_HIDDEN))
	{
		return true;
	}

	auto cutItem = m_cutCopiedItemManager.GetCutItem();

	if (cutItem && cutItem == item)
	{
		return true;
	}

	return false;
}

bool ShellTreeView::TestItemAttributes(ShellTreeNode *node, SFGAOF attributes) const
{
	SFGAOF commonAttributes = attributes;
	HRESULT hr = node->GetShellItem()->GetAttributes(commonAttributes, &commonAttributes);

	if (FAILED(hr))
	{
		return false;
	}

	return (commonAttributes & attributes) == attributes;
}

void ShellTreeView::UpdateItemState(HTREEITEM item, UINT stateMask, UINT state)
{
	TVITEM tvItem;
	tvItem.mask = TVIF_HANDLE | TVIF_STATE;
	tvItem.hItem = item;
	tvItem.stateMask = stateMask;
	tvItem.state = state;
	[[maybe_unused]] bool res = TreeView_SetItem(m_hTreeView, &tvItem);
	assert(res);
}

ShellBrowserImpl *ShellTreeView::GetSelectedShellBrowser() const
{
	return m_browser->GetActivePane()->GetTabBar()->GetSelectedTab().GetShellBrowserImpl();
}

void ShellTreeView::CutCopiedItemManager::SetCopiedItem(IDataObject *clipboardDataObject)
{
	SetDataInternal(nullptr, clipboardDataObject);
}

void ShellTreeView::CutCopiedItemManager::SetCutItem(HTREEITEM cutItem,
	IDataObject *clipboardDataObject)
{
	SetDataInternal(cutItem, clipboardDataObject);
}

void ShellTreeView::CutCopiedItemManager::ClearCutCopiedItem()
{
	SetDataInternal(nullptr, nullptr);
}

void ShellTreeView::CutCopiedItemManager::SetDataInternal(HTREEITEM cutItem,
	IDataObject *clipboardDataObject)
{
	if (cutItem != m_cutItem)
	{
		HTREEITEM previousCutItem = m_cutItem;
		m_cutItem = cutItem;
		cutItemChangedSignal.m_signal(previousCutItem, cutItem);
	}

	m_clipboardDataObject = clipboardDataObject;
}

HTREEITEM ShellTreeView::CutCopiedItemManager::GetCutItem() const
{
	return m_cutItem;
}

IDataObject *ShellTreeView::CutCopiedItemManager::GetCutCopiedClipboardDataObject() const
{
	return m_clipboardDataObject.get();
}
