#include "MenuBar.h"
#include "imgui.h"

void MenuBar::Render(const MenuBarCallbacks& callbacks)
{
	if (!ImGui::BeginMainMenuBar())
	{
		return;
	}

	const auto drawAction = [](const char* label, const std::function<void()>& action, bool available = true)
		{
			const bool enabled = available && static_cast<bool>(action);
			if (ImGui::MenuItem(label, nullptr, false, enabled))
			{
				action();
			}
		};

	//---------------------------------------------------------------
	// File menu.
	//---------------------------------------------------------------
	if (ImGui::BeginMenu("File"))
	{
		if (ImGui::BeginMenu("New Material", static_cast<bool>(callbacks.onNewMaterial)))
		{
			if (ImGui::MenuItem("HLSL Material"))
			{
				callbacks.onNewMaterial(ShaderSourceEditMode::HLSL);
			}

			if (ImGui::MenuItem("Graph Material"))
			{
				callbacks.onNewMaterial(ShaderSourceEditMode::Graph);
			}

			ImGui::EndMenu();
		}

		drawAction("Open Material…", callbacks.onOpenMaterial);
		drawAction("Save Material", callbacks.onSaveMaterial, callbacks.canSave);
		drawAction("Save As…", callbacks.onSaveMaterialAs, callbacks.canSave);
		ImGui::EndMenu();
	}

	//---------------------------------------------------------------
	// Shader menu.
	//---------------------------------------------------------------
	if (ImGui::BeginMenu("Shader"))
	{
		drawAction("Open shader source…", callbacks.onOpenMaterialShaderSource);
		ImGui::EndMenu();
	}

	ImGui::EndMainMenuBar();
}
