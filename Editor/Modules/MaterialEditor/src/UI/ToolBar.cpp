#include "ToolBar.h"
#include "Core/EditorCallbacks.h"

#include "imgui.h"
#include "imgui_internal.h"

void ToolBar::Render(const ToolBarCallbacks& callbacks)
{
	const float height = ImGui::GetFrameHeight() + 2.0f * ImGui::GetStyle().WindowPadding.y;

	constexpr ImGuiWindowFlags flags =
		ImGuiWindowFlags_NoScrollbar |
		ImGuiWindowFlags_NoScrollWithMouse |
		ImGuiWindowFlags_NoSavedSettings;

	bool compileRequested = false;

	if (ImGui::BeginViewportSideBar(
		"##MaterialEditorToolbar",
		ImGui::GetMainViewport(),
		ImGuiDir_Up,
		height,
		flags))
	{
		ImGui::BeginDisabled(!callbacks.onCompileMaterialShader);
		compileRequested = ImGui::Button("Compile");
		ImGui::EndDisabled();
	}

	ImGui::End();

	if (compileRequested && callbacks.onCompileMaterialShader)
	{
		callbacks.onCompileMaterialShader();
	}
}
