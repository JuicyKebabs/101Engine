#include "App/App.h"
#include "Engine/Core/Path/PathManager.h"
#include "Engine/Core/Path/ExecutablePath.h"

#include <objbase.h>
#include <system_error>

int WINAPI WinMain(
	HINSTANCE,
	HINSTANCE,
	LPSTR,
	int)
{
	const auto executablePath = GetExecutableDirectory() / L"101Game.exe";

#ifdef ENGINE101_PACKAGED_SHADER_VARIANTS
	std::error_code projectFileError;

	const bool hasLocalProjectFile =
		std::filesystem::is_regular_file(
			executablePath.parent_path() / L"project.101",
			projectFileError);

	if (!hasLocalProjectFile)
	{
		MessageBoxW(nullptr, L"The game package is missing project.101.", L"101Engine", MB_OK);
		return EXIT_FAILURE;
	}
#endif

	if (!PathManager::Initialize(executablePath.string()))
	{
		MessageBoxW(
			nullptr,
			L"project.101 is not found",
			L"101Engine",
			MB_OK);
		return EXIT_FAILURE;
	}

	const HRESULT comStatus = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

	if (FAILED(comStatus))
	{
		return EXIT_FAILURE;
	}

	int exitCode = EXIT_FAILURE;
	App* app = App::GetInstance();

	try
	{
		if (app->Initialize())
		{
			// Run retains rendering/Resize failure across the shared cleanup.
			exitCode = app->Run();
		}
	}
	catch (const std::exception& error)
	{
		MessageBoxA(
			nullptr,
			error.what(),
			"101Engine",
			MB_OK);
	}

	// Partial initialization follows the same reverse ownership order.
	app->Terminate();
	CoUninitialize();

	return exitCode;
}
