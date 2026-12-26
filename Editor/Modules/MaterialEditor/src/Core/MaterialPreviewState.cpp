#include "MaterialPreviewState.h"
#include "MaterialEditState.h"
#include "MaterialFileDialog.h"

#include "Renderer/Renderer.h"

#include "Engine/Resource/AssetManager.h"

namespace
{

using MaterialFileDialog::ReportError;

rendering::Result MaterialAssetToShaderDesc(
	const MaterialAsset& asset,
	rendering::ShaderMaterialDesc& output,
	AssetManager& assetManager)
{
	const auto loadedShader = assetManager.LoadAsset(asset.shader);
	const auto shaderHandle = loadedShader.GetHandle<MaterialShaderAssetHandle>();
	const auto* shader = shaderHandle ? assetManager.FindAssetContent(*shaderHandle) : nullptr;

	if (!shader)
	{
		if (!loadedShader.result.IsSuccess())
		{
			return loadedShader.result;
		}

		return { false, "The preview requires a material shader asset." };
	}

	rendering::ShaderMaterialDesc candidate;

	candidate.shader = shader->handle;
	candidate.renderSettings = asset.renderSettings;
	candidate.parameters.reserve(asset.parameters.size());

	// Convert parameters.
	for (const auto& assetParam : asset.parameters)
	{
		rendering::MaterialParameter parameter;
		auto result = ConvertMaterialParameter(assetParam, [&](const Guid& guid)
			{
				const auto handle = assetManager.LoadAsset(guid).GetHandle<TextureAssetHandle>();
				const auto* texture = handle ? assetManager.FindAssetContent(*handle) : nullptr;
				return texture ? texture->texture : rendering::TextureHandle{};
			}, parameter);

		if (!result.IsSuccess())
		{
			return result;
		}

		candidate.parameters.push_back(std::move(parameter));
	}

	output = std::move(candidate);

	return {};
}

}

bool MaterialPreviewState::NeedsShaderUpdate(const rendering::MaterialShaderDesc& shaderDesc) const
{
	return !m_previewShaderHandle.has_value() || (shaderDesc != m_lastShaderDesc);
}

bool MaterialPreviewState::NeedsAssetUpdate(const MaterialAsset& asset) const
{
	return !m_previewMaterialHandle.has_value() || (asset != m_lastAsset);
}

bool MaterialPreviewState::UpdatePreviewMaterial(
	rendering::Renderer& renderer,
	AssetManager& assetManager,
	MaterialEditState& editingState)
{
	auto snapshot = *editingState.GetEditingAsset();

	if (!NeedsAssetUpdate(snapshot))
	{
		return true;
	}

	const HWND owner = GetActiveWindow();

	//---------------------------------------------------------------------------------
	// Register Material Shader if it is not yet registered or changed.
	//---------------------------------------------------------------------------------
	rendering::MaterialShaderHandle shaderHandle;





	//---------------------------------------------------------------------------------
	// Analyze the renewed editing shader source to extract the parameters.
	//---------------------------------------------------------------------------------
	std::vector<rendering::MaterialParameter> parameters;





	//---------------------------------------------------------------------------------
	// Construct the shader material description from the material handle 
	// and material render settings and analyzed parameters.
	//---------------------------------------------------------------------------------
	rendering::ShaderMaterialDesc desc;
	desc.shader = shaderHandle;
	desc.renderSettings = snapshot.renderSettings;
	desc.parameters = parameters;

	//---------------------------------------------------------------------------------
	// Register or update the preview material with the new description.
	//---------------------------------------------------------------------------------
	auto previewHandle = m_previewMaterialHandle;

	if (!previewHandle.has_value())
	{// Create a new material for the preview if one does not exist.
		auto result = renderer.RegisterMaterial(desc);

		if (!result.result.IsSuccess())
		{
			ReportError(owner, result.result);
			return false;
		}

		m_previewMaterialHandle = result.handle;
	}
	else
	{// Update the existing preview material with the new asset data.
		auto result = renderer.UpdateMaterial(previewHandle.value(), desc);

		if (!result.IsSuccess())
		{
			ReportError(owner, result);
			return false;
		}
	}

	return true;

}