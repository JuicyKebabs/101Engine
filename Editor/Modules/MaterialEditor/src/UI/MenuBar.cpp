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
		drawAction("New Material", callbacks.onNewMaterial);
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
		drawAction("New Material Shader…", callbacks.onNewMaterialShader);
		drawAction("Open Material Shader…", callbacks.onOpenMaterialShader);
		ImGui::EndMenu();
	}

	ImGui::EndMainMenuBar();
}