// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "ShellBrowserImpl.h"
#include "AppServices.h"
#include "Config.h"
#include "ItemData.h"
#include "SortHelper.h"
#include "SortModes.h"
#include "TagStore.h"
#include "ViewModes.h"
#include <Shlwapi.h>
#include <gdiplus.h>
#include <propkey.h>
#include <cassert>

void ShellBrowserImpl::SortFolder()
{
	SendMessage(m_listView, LVM_SORTITEMS, reinterpret_cast<WPARAM>(this),
		reinterpret_cast<LPARAM>(SortStub));

	if (m_folderSettings.viewMode == ViewMode::Details)
	{
		ApplyHeaderSortArrow();
	}
}

int CALLBACK ShellBrowserImpl::SortStub(LPARAM lParam1, LPARAM lParam2, LPARAM lParamSort)
{
	auto *pShellBrowser = reinterpret_cast<ShellBrowserImpl *>(lParamSort);
	return pShellBrowser->Sort(static_cast<int>(lParam1), static_cast<int>(lParam2));
}

/* Also see NBookmarkHelper::Sort. */
int CALLBACK ShellBrowserImpl::Sort(int InternalIndex1, int InternalIndex2) const
{
	int comparisonResult = 0;
	const auto &item1 = m_itemInfoMap.at(InternalIndex1);
	const auto &item2 = m_itemInfoMap.at(InternalIndex2);
	const auto &settings = m_config->globalFolderSettings;
	const bool isFolder1 = WI_IsFlagSet(item1.wfd.dwFileAttributes, FILE_ATTRIBUTE_DIRECTORY);
	const bool isFolder2 = WI_IsFlagSet(item2.wfd.dwFileAttributes, FILE_ATTRIBUTE_DIRECTORY);
	const auto compareNames = [&settings](const wchar_t *left, const wchar_t *right)
	{
		return settings.useNaturalSortOrder ? StrCmpLogicalW(left, right) : StrCmpIW(left, right);
	};

	/* Folders will by default be sorted separately from files,
	except in the recycle bin. */
	if (!settings.displayMixedFilesAndFolders && !m_directoryState.isRecycleBin
		&& isFolder1 != isFolder2)
	{
		comparisonResult = isFolder1 ? -1 : 1;
	}
	else if (m_folderSettings.sortMode == SortMode::Name && !item1.bDrive && !item2.bDrive)
	{
		const auto name1 = ProcessItemFileName(item1.displayName.c_str(), item1.wfd.dwFileAttributes,
			settings);
		const auto name2 = ProcessItemFileName(item2.displayName.c_str(), item2.wfd.dwFileAttributes,
			settings);
		comparisonResult = compareNames(name1.c_str(), name2.c_str());
	}
	else if (m_folderSettings.sortMode == SortMode::Tags)
	{
		if (m_showFileMetadata)
		{
			auto *tags = m_appServices->GetTagStore();
			const auto &left = tags->GetText(item1.parsingName);
			const auto &right = tags->GetText(item2.parsingName);
			comparisonResult = StrCmpLogicalW(left.c_str(), right.c_str());
		}
	}
	else
	{
		const auto basicItemInfo1 = getBasicItemInfo(InternalIndex1);
		const auto basicItemInfo2 = getBasicItemInfo(InternalIndex2);
		switch (m_folderSettings.sortMode)
		{
		case SortMode::Name:
			comparisonResult =
				SortByName(basicItemInfo1, basicItemInfo2, m_config->globalFolderSettings);
			break;

		case SortMode::Type:
			comparisonResult = SortByType(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::Size:
			comparisonResult = SortBySize(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::DateModified:
			comparisonResult = SortByDate(basicItemInfo1, basicItemInfo2, DateType::Modified);
			break;

		case SortMode::TotalSize:
			comparisonResult = SortByTotalSize(basicItemInfo1, basicItemInfo2, TRUE);
			break;

		case SortMode::FreeSpace:
			comparisonResult = SortByTotalSize(basicItemInfo1, basicItemInfo2, FALSE);
			break;

		case SortMode::DateDeleted:
			comparisonResult =
				SortByItemDetails(basicItemInfo1, basicItemInfo2, &SCID_DATE_DELETED);
			break;

		case SortMode::OriginalLocation:
			comparisonResult =
				SortByItemDetails(basicItemInfo1, basicItemInfo2, &SCID_ORIGINAL_LOCATION);
			break;

		case SortMode::Attributes:
			comparisonResult = SortByAttributes(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::RealSize:
			comparisonResult = SortByRealSize(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::ShortName:
			comparisonResult = SortByShortName(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::Owner:
			comparisonResult = SortByOwner(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::ProductName:
			comparisonResult =
				SortByVersionInfo(basicItemInfo1, basicItemInfo2, VersionInfoType::ProductName);
			break;

		case SortMode::Company:
			comparisonResult =
				SortByVersionInfo(basicItemInfo1, basicItemInfo2, VersionInfoType::Company);
			break;

		case SortMode::Description:
			comparisonResult =
				SortByVersionInfo(basicItemInfo1, basicItemInfo2, VersionInfoType::Description);
			break;

		case SortMode::FileVersion:
			comparisonResult =
				SortByVersionInfo(basicItemInfo1, basicItemInfo2, VersionInfoType::FileVersion);
			break;

		case SortMode::ProductVersion:
			comparisonResult =
				SortByVersionInfo(basicItemInfo1, basicItemInfo2, VersionInfoType::ProductVersion);
			break;

		case SortMode::ShortcutTo:
			comparisonResult = SortByShortcutTo(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::HardLinks:
			comparisonResult = SortByHardlinks(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::Extension:
			comparisonResult = SortByExtension(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::Created:
			comparisonResult = SortByDate(basicItemInfo1, basicItemInfo2, DateType::Created);
			break;

		case SortMode::Accessed:
			comparisonResult = SortByDate(basicItemInfo1, basicItemInfo2, DateType::Accessed);
			break;

		case SortMode::Title:
			comparisonResult = SortByItemDetails(basicItemInfo1, basicItemInfo2, &PKEY_Title);
			break;

		case SortMode::Subject:
			comparisonResult = SortByItemDetails(basicItemInfo1, basicItemInfo2, &PKEY_Subject);
			break;

		case SortMode::Authors:
			comparisonResult = SortByItemDetails(basicItemInfo1, basicItemInfo2, &PKEY_Author);
			break;

		case SortMode::Keywords:
			comparisonResult = SortByItemDetails(basicItemInfo1, basicItemInfo2, &PKEY_Keywords);
			break;

		case SortMode::Comments:
			comparisonResult = SortByItemDetails(basicItemInfo1, basicItemInfo2, &PKEY_Comment);
			break;

		case SortMode::CameraModel:
			comparisonResult =
				SortByImageProperty(basicItemInfo1, basicItemInfo2, PropertyTagEquipModel);
			break;

		case SortMode::DateTaken:
			comparisonResult =
				SortByImageProperty(basicItemInfo1, basicItemInfo2, PropertyTagDateTime);
			break;

		case SortMode::Width:
			comparisonResult =
				SortByImageProperty(basicItemInfo1, basicItemInfo2, PropertyTagImageWidth);
			break;

		case SortMode::Height:
			comparisonResult =
				SortByImageProperty(basicItemInfo1, basicItemInfo2, PropertyTagImageHeight);
			break;

		case SortMode::VirtualComments:
			comparisonResult = SortByVirtualComments(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::FileSystem:
			comparisonResult = SortByFileSystem(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::NumPrinterDocuments:
			comparisonResult = SortByPrinterProperty(basicItemInfo1, basicItemInfo2,
				PrinterInformationType::NumJobs);
			break;

		case SortMode::PrinterStatus:
			comparisonResult = SortByPrinterProperty(basicItemInfo1, basicItemInfo2,
				PrinterInformationType::Status);
			break;

		case SortMode::PrinterComments:
			comparisonResult = SortByPrinterProperty(basicItemInfo1, basicItemInfo2,
				PrinterInformationType::Comments);
			break;

		case SortMode::PrinterLocation:
			comparisonResult = SortByPrinterProperty(basicItemInfo1, basicItemInfo2,
				PrinterInformationType::Location);
			break;

		case SortMode::NetworkAdapterStatus:
			comparisonResult = SortByNetworkAdapterStatus(basicItemInfo1, basicItemInfo2);
			break;

		case SortMode::MediaBitrate:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Bitrate);
			break;

		case SortMode::MediaCopyright:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Copyright);
			break;

		case SortMode::MediaDuration:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Duration);
			break;

		case SortMode::MediaProtected:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Protected);
			break;

		case SortMode::MediaRating:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Rating);
			break;

		case SortMode::MediaAlbumArtist:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::AlbumArtist);
			break;

		case SortMode::MediaAlbum:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::AlbumTitle);
			break;

		case SortMode::MediaBeatsPerMinute:
			comparisonResult = SortByMediaMetadata(basicItemInfo1, basicItemInfo2,
				MediaMetadataType::BeatsPerMinute);
			break;

		case SortMode::MediaComposer:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Composer);
			break;

		case SortMode::MediaConductor:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Conductor);
			break;

		case SortMode::MediaDirector:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Director);
			break;

		case SortMode::MediaGenre:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Genre);
			break;

		case SortMode::MediaLanguage:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Language);
			break;

		case SortMode::MediaBroadcastDate:
			comparisonResult = SortByMediaMetadata(basicItemInfo1, basicItemInfo2,
				MediaMetadataType::BroadcastDate);
			break;

		case SortMode::MediaChannel:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Channel);
			break;

		case SortMode::MediaStationName:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::StationName);
			break;

		case SortMode::MediaMood:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Mood);
			break;

		case SortMode::MediaParentalRating:
			comparisonResult = SortByMediaMetadata(basicItemInfo1, basicItemInfo2,
				MediaMetadataType::ParentalRating);
			break;

		case SortMode::MediaParentalRatingReason:
			comparisonResult = SortByMediaMetadata(basicItemInfo1, basicItemInfo2,
				MediaMetadataType::ParentalRatingReason);
			break;

		case SortMode::MediaPeriod:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Period);
			break;

		case SortMode::MediaProducer:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Producer);
			break;

		case SortMode::MediaPublisher:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Publisher);
			break;

		case SortMode::MediaWriter:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Writer);
			break;

		case SortMode::MediaYear:
			comparisonResult =
				SortByMediaMetadata(basicItemInfo1, basicItemInfo2, MediaMetadataType::Year);
			break;

		default:
			assert(false);
			break;
		}
	}

	if (comparisonResult == 0)
	{
		/* By default, items that are equal will be sub-sorted
		by their display names. */
		comparisonResult = compareNames(item1.displayName.c_str(), item2.displayName.c_str());
	}

	if (m_folderSettings.sortDirection == SortDirection::Descending)
	{
		comparisonResult = -comparisonResult;
	}

	return comparisonResult;
}
