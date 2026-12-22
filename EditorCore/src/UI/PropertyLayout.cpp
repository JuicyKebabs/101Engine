#include "editorCore/UI/PropertyLayout.h"

#include "imgui.h"

namespace editor::ui
{

bool BeginPropertyTable(const char* id)
{
	if (!ImGui::BeginTable( id, 2, ImGuiTableFlags_Resizable))
	{
		return false;
	}

	ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.4f);
	ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.6f);

	return true;
}

void BeginPropertyRow(const char* label)
{
	ImGui::TableNextRow();

	ImGui::TableSetColumnIndex(0);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(label);

	ImGui::TableSetColumnIndex(1);
	ImGui::SetNextItemWidth(-FLT_MIN);
}

void EndPropertyTable()
{
	ImGui::EndTable();
}

}