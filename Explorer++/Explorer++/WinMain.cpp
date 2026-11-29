// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "App.h"
#include "CommandLine.h"
#include "StartupCommandLineProcessor.h"
#include "../Helper/SystemClipboardStore.h"
#include <boost/locale.hpp>

namespace
{

void InitializeLocale();

}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow)
{
	UNREFERENCED_PARAMETER(hInstance);
	UNREFERENCED_PARAMETER(hPrevInstance);
	UNREFERENCED_PARAMETER(lpCmdLine);
	UNREFERENCED_PARAMETER(nCmdShow);

	// Attach to the parent console so command-line help and errors are visible.
	auto consoleCleanup = AttachParentConsole();

	InitializeLocale();

	auto commandLineInfo = CommandLine::Parse(GetCommandLine());

	if (std::holds_alternative<CommandLine::ExitInfo>(commandLineInfo))
	{
		return std::get<CommandLine::ExitInfo>(commandLineInfo).exitCode;
	}

	const auto &commandLineSettings = std::get<CommandLine::Settings>(commandLineInfo);

	auto clipboardStore = std::make_unique<SystemClipboardStore>();
	auto exitCode =
		StartupCommandLineProcessor::Process(&commandLineSettings, clipboardStore.get());
	clipboardStore.reset();

	if (exitCode)
	{
		return *exitCode;
	}

	App app(&commandLineSettings);
	return app.Run();
}

namespace
{

void InitializeLocale()
{
	auto backendManager = boost::locale::localization_backend_manager::global();
	backendManager.select("winapi");
	boost::locale::localization_backend_manager::global(backendManager);

	// Use the system default locale.
	boost::locale::generator gen;
	std::locale::global(gen(""));
}

}
