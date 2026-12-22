#pragma once

#include "imgui.h"
#include "EditorCore/UI/EditorTheme.h"

#include <string>
#include <cstdint>

//--------------------------------------------------------------------
// EditorLaunchInfo
// The information for the launch of the editor application instance.
//--------------------------------------------------------------------

namespace editor::core
{

// Settings for the ImGui context used
// by the editor application instance.
struct ImGuiSettings
{
	std::string layoutDataPath;					// Where the .ini file for ImGui layout data is stored.
	editor::theme::EditorFontConfig fontConfig;	// Font configuration for ImGui.
};


struct EditorLaunchInfo
{
	std::wstring windowTitle = L"101Editor";
	std::uint32_t windowWidth = 1280;
	std::uint32_t windowHeight = 720;

	ImGuiSettings imguiSettings;
};

}
