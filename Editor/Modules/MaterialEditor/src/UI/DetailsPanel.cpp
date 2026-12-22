#include "DetailsPanel.h"
#include "EditorCore/UI/MaterialParameterEditor.h"
#include "EditorCore/UI/AssetPicker.h"
#include "EditorCore/UI/PropertyLayout.h"

#include "imgui.h"

namespace
{

namespace fs = std::filesystem;

void RenderMaterialShaderAsset(
	const DetailsPanelCallbacks& callbacks,
	const Guid& assetId,
	const AssetManager& assetManager)
{
	if (!editor::ui::BeginPropertyTable("ShaderTable"))
	{
		return;
	}

	Guid selected;

	editor::ui::BeginPropertyRow("Material Shader");

	const bool changed = AssetPicker::Draw(
		"##Shader",
		assetManager,
		AssetType::MaterialShader,
		assetId,
		selected);

	// Check whether the assigned shader exists.
	const auto* entry = assetId.IsValid()
		? assetManager.GetAssetEntry(assetId)
		: nullptr;

	const bool canOpen =
		!changed &&
		entry &&
		entry->type == AssetType::MaterialShader;

	ImGui::BeginDisabled(!canOpen);

	const bool opened = ImGui::Button("Open in Visual Studio");

	ImGui::EndDisabled();

	editor::ui::EndPropertyTable();

	// Notify after rendering the UI.
	if (changed)
	{
		callbacks.onShaderChanged(selected);
	}
	else if (opened)
	{
		const auto& shaderPath = assetManager.GetAssetPath(assetId);

		if (!shaderPath.empty() && fs::exists(shaderPath))
		{
			callbacks.onShaderOpened(std::filesystem::path(shaderPath));
		}
	}
}

void RenderSettings(const DetailsPanelCallbacks& callbacks, const rendering::MaterialRenderSettings& settings)
{
	if (!editor::ui::BeginPropertyTable("SettingsTable"))
	{
		return;
	}

	int blendMode = static_cast<int>(settings.blend);
	int depthMode = static_cast<int>(settings.depth);
	int cullMode = static_cast<int>(settings.cull);
	int fillMode = static_cast<int>(settings.fill);

	// Blend mode combo box.
	editor::ui::BeginPropertyRow("Blend Mode");

	const char* blendModeNames[] = { "Opaque", "Alpha" };

	if (ImGui::Combo(
		"##Blend Mode",
		&blendMode,
		blendModeNames,
		IM_ARRAYSIZE(blendModeNames)))
	{
		callbacks.onBlendModeChanged(static_cast<rendering::BlendMode>(blendMode));
	}

	// Depth mode combo box.
	editor::ui::BeginPropertyRow("Depth Mode");

	const char* depthModeNames[] = { "Disabled", "Read Only", "Read/Write" };

	if (ImGui::Combo(
		"##Depth Mode",
		&depthMode,
		depthModeNames,
		IM_ARRAYSIZE(depthModeNames)))
	{
		callbacks.onDepthModeChanged(static_cast<rendering::DepthMode>(depthMode));
	}

	// Cull mode combo box.
	editor::ui::BeginPropertyRow("Cull Mode");

	const char* cullModeNames[] = { "None", "Front", "Back" };

	if (ImGui::Combo(
		"##Cull Mode",
		&cullMode,
		cullModeNames,
		IM_ARRAYSIZE(cullModeNames)))
	{
		callbacks.onCullModeChanged(static_cast<rendering::CullMode>(cullMode));
	}

	// Fill mode combo box.
	editor::ui::BeginPropertyRow("Fill Mode");

	const char* fillModeNames[] = { "Solid", "Wireframe"};

	if (ImGui::Combo(
		"##Fill Mode",
		&fillMode,
		fillModeNames,
		IM_ARRAYSIZE(fillModeNames)))
	{
		callbacks.onFillModeChanged(static_cast<rendering::FillMode>(fillMode));
	}

	editor::ui::EndPropertyTable();
}

void RenderParameters(
	const DetailsPanelCallbacks& callbacks,
	const std::vector<MaterialAssetParameter>& parameters,
	const AssetManager& assetManager)
{
	if (!editor::ui::BeginPropertyTable("ParametersTable"))
	{
		return;
	}

	for(const auto& parameter : parameters)
	{
		ImGui::PushID(parameter.name.c_str());
		editor::ui::BeginPropertyRow(parameter.name.c_str());

		MaterialAssetValue value = parameter.defaultValue;

		if (editor::ui::EditMaterialParameter("##Value", value, assetManager))
		{
			callbacks.onParameterChanged(parameter.name, value);
		}

		ImGui::PopID();
	}

	editor::ui::EndPropertyTable();
}

}

void DetailsPanel::Render(
	const DetailsPanelCallbacks& callbacks,
	const MaterialAsset* asset,
	const AssetManager& assetManager)
{
	if (ImGui::Begin("Details", nullptr))
	{

		if (!asset)
		{
			ImGui::TextUnformatted("No material asset loaded.");
			ImGui::End();
			return;
		}

		if (ImGui::CollapsingHeader(
			"Material Shader",
			ImGuiTreeNodeFlags_DefaultOpen))
		{
			RenderMaterialShaderAsset(callbacks, asset->shader, assetManager);
		}

		if (ImGui::CollapsingHeader(
			"Render Settings",
			ImGuiTreeNodeFlags_DefaultOpen))
		{

			RenderSettings(callbacks, asset->renderSettings);
		}

		if (ImGui::CollapsingHeader(
			"Material Parameters",
			ImGuiTreeNodeFlags_DefaultOpen))
		{
			RenderParameters(callbacks, (*asset).parameters, assetManager);
		}
	}

	ImGui::End();
}
