#include "EditorCore/EditorApplicationInstance.h"
#include "Modules/SceneEditor/SceneEditorModule.h"
#include "Engine/Core/Path/PathManager.h"
#include "Engine/Core/Path/ExecutablePath.h"

#include <objbase.h>
#include <memory>
#include <exception>
#include <cstdlib>

int WINAPI WinMain(
	HINSTANCE,
	HINSTANCE,
	LPSTR,
	int)
{
	const auto executablePath = GetExecutableDirectory() / L"101SceneEditor.exe";

	if (!PathManager::Initialize(executablePath.string()))
	{
		MessageBoxW(
			nullptr,
			L"project.101 is not found",
			L"101Engine",
			MB_OK);
		return EXIT_FAILURE;
	}

	const HRESULT comStatus = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

	if (FAILED(comStatus))
	{
		return EXIT_FAILURE;
	}

	int exitCode = EXIT_FAILURE;

	try
	{
		editor::core::EditorLaunchInfo launchInfo;
		launchInfo.windowTitle = L"101SceneEditor";
		launchInfo.windowWidth = 1920;
		launchInfo.windowHeight = 1080;
		launchInfo.imguiSettings.layoutDataPath = "Saved/Editor/imgui.ini";
		launchInfo.imguiSettings.fontConfig = {"C:/Windows/Fonts/Meiryo.ttc", 18.0f, 0};

		editor::core::EditorApplicationInstance app(std::make_unique<SceneEditorModule>());
		exitCode = app.Run(launchInfo);
	}
	catch (const std::exception& error)
	{
		MessageBoxA(
			nullptr,
			error.what(),
			"101Engine",
			MB_OK);
	}

	CoUninitialize();
	return exitCode;
}
