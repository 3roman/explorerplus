// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include "../Helper/ShellHelper.h"
#include <memory>
#include <optional>
#include <vector>

class DirectoryWatcher;
class ShellTreeNode;

using ShellTreeNodes = std::vector<std::unique_ptr<ShellTreeNode>>;

enum class ShellTreeNodeType
{
	// The node is a root node in the tree. Note that this isn't related to whether or not the
	// associated shell item is at the root of the namespace. That is, it's valid to have an
	// arbitrary shell item (or multiple shell items) displayed at the root level.
	Root,

	// Any node under a root node is classed as a child node.
	Child,

	// A child displayed below a node outside its actual shell namespace.
	AbsoluteChild
};

class ShellTreeNode
{
public:
	ShellTreeNode(ShellTreeNodeType type, PCIDLIST_ABSOLUTE pidl, IShellItem2 *shellItem,
		std::optional<int> customIcon);
	~ShellTreeNode();

	int GetId() const;
	std::optional<int> GetCustomIcon() const;
	IShellItem2 *GetShellItem() const;
	ShellTreeNodeType GetType() const;
	unique_pidl_absolute GetFullPidl() const;

	void UpdateItemDetails(PCIDLIST_ABSOLUTE simpleUpdatedPidl);

	const DirectoryWatcher *GetDirectoryWatcher() const;
	void SetDirectoryWatcher(std::unique_ptr<DirectoryWatcher> directoryWatcher);

	ShellTreeNode *GetParent();

	ShellTreeNode *AddChild(std::unique_ptr<ShellTreeNode> node);
	std::unique_ptr<ShellTreeNode> RemoveChild(ShellTreeNode *child);
	void RemoveAllChildren();

	const ShellTreeNodes &GetChildren() const;

private:
	void UpdateShellItem(PCIDLIST_ABSOLUTE simpleUpdatedPidl);
	bool ShouldRecreateShellItem(PCIDLIST_ABSOLUTE simpleUpdatedPidl);

	const int m_id = idCounter++;

	static inline int idCounter = 0;

	ShellTreeNodeType m_type;
	std::optional<int> m_customIcon;

	// Root items and children placed outside their actual namespace keep their full PIDL.
	unique_pidl_absolute m_absolutePidl;

	// Other children keep a PIDL relative to their parent.
	unique_pidl_child m_childPidl;

	// The shell item corresponding to this node. Note that the pidl of the shell item may become
	// out of date. When a parent item is renamed, the pidl of a child item, as retrieved by
	// GetFullPidl(), will be correct, since pidls are generated dynamically. The shell item for the
	// parent will be updated, but the shell items for the children will be left as-is, with the
	// shell item for a particular child only being updated if the child is updated.
	// That should be ok, since the shell item caches data. It does, however, mean that calling
	// SHGetIDListFromObject() on the shell item is invalid in general. The returned pidl may refer
	// to an item at its previous path. Only GetFullPidl() should be used to retrieve the pidl of a
	// node.
	wil::com_ptr_nothrow<IShellItem2> m_shellItem;

	std::unique_ptr<DirectoryWatcher> m_directoryWatcher;

	ShellTreeNode *m_parent = nullptr;
	ShellTreeNodes m_children;
};
