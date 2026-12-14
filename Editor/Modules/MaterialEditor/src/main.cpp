#include "EditorCore/EditorApplicationInstance.h"
#include "Engine/Core/Path/ExecutablePath.h"
#include "Engine/Core/Path/PathManager.h"

#include <cstdlib>
#include <exception>
#include <memory>
#include <objbase.h>

namespace
{

class MaterialEditorModule final : public editor::core::IEditorModule
{
public:
	bool Initialize(editor::core::EditorContext&) override { return true; }
	void Update(float) override {}
	void DrawUI() override {}
	void Finalize() override {}

	rendering::Result AppendRenderData(rendering::FrameRenderData&) override
	{
		return {};
	}
};

}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
	const auto executablePath = GetExecutableDirectory() / L"101MaterialEditor.exe";
	if (!PathManager::Initialize(executablePath.string()))
	{
		MessageBoxW(nullptr, L"project.101 is not found", L"101MaterialEditor", MB_OK);
		return EXIT_FAILURE;
	}

	if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
	{
		return EXIT_FAILURE;
	}

	int exitCode = EXIT_FAILURE;
	try
	{
		editor::core::EditorLaunchInfo launchInfo;
		launchInfo.windowTitle = L"101MaterialEditor";
		launchInfo.imguiSettings.layoutDataPath = "Editor/Modules/MaterialEditor/saved/imgui.ini";
		launchInfo.imguiSettings.fontConfig = {"C:/Windows/Fonts/Meiryo.ttc", 18.0f, 0};

		editor::core::EditorApplicationInstance app(std::make_unique<MaterialEditorModule>());
		exitCode = app.Run(launchInfo);
	}
	catch (const std::exception& error)
	{
		MessageBoxA(nullptr, error.what(), "101MaterialEditor", MB_OK);
	}

	CoUninitialize();
	return exitCode;
}
