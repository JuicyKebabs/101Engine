#include "MaterialPreviewState.h"
#include "MaterialEditState.h"
#include "MaterialFileDialog.h"

#include "Renderer/Renderer.h"

#include "Engine/Resource/AssetManager.h"

namespace
{

using MaterialFileDialog::ReportError;

rendering::Result BuildPreviewShaderDesc(
	const MaterialEditState& editState,
	AssetManager& assetManager,
	rendering::MaterialShaderDesc& output)
{
	return rendering::Result::Success();
}

void PreserveMaterialParameterValues(
	const std::vector<MaterialAssetParameter>& previousParameters,
	std::vector<MaterialAssetParameter>& renewedParameters)
{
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
	const HWND owner = GetActiveWindow();

	if (!editingState.HasAsset())
	{
		return false;
	}

	auto snapshot = *editingState.GetEditingAsset();
	const bool assetChanged = NeedsAssetUpdate(snapshot);

	//---------------------------------------------------------------------------------
	// Register Material Shader if it is not yet registered or changed.
	//---------------------------------------------------------------------------------

	// Prepare the shader description from the material shader asset.
	rendering::MaterialShaderDesc shaderDesc;
	auto result = BuildPreviewShaderDesc(editingState, assetManager, shaderDesc);

	if (!result.IsSuccess())
	{
		ReportError(owner, result);
		return false;
	}

	// If neither the material shader nor the material asset has changed, no update is needed.
	const bool shaderChanged = NeedsShaderUpdate(shaderDesc);

	if (!shaderChanged && !assetChanged)
	{
		return true;
	}

	//---------------------------------------------------------------------------------
	// Analyze the renewed editing shader source to extract the parameters.
	//---------------------------------------------------------------------------------
	
	// Apply the analyzed parameters to the editing material asset and its snapshot.
	std::vector<MaterialAssetParameter> analyzedParameters;

	result = AnalyzeMaterialParameters(
		shaderDesc,
		analyzedParameters);

	if (!result.IsSuccess())
	{
		ReportError(owner, result);
		return false;
	}

	// Take over the parameter values whose name and type are matched
	// between the previous and renewed parameter declarations.
	PreserveMaterialParameterValues(
		snapshot.parameters,
		analyzedParameters);

	snapshot.parameters = std::move(analyzedParameters);

	//---------------------------------------------------------------------------------
	// Construct the shader material description from the material handle 
	// and material render settings and analyzed parameters.
	//---------------------------------------------------------------------------------
	rendering::ShaderMaterialDesc desc;
	desc.renderSettings = snapshot.renderSettings;
	desc.parameters.reserve(snapshot.parameters.size());

	// Convert MaterialAssetParameter to rendering::MaterialParameter for the shader material description.
	for (const auto& assetParam : snapshot.parameters)
	{
		rendering::MaterialParameter parameter;

		result = ConvertMaterialParameter(
			assetParam,
			[&](const Guid& guid)
			{
				const auto handle = assetManager.LoadAsset(guid).GetHandle<TextureAssetHandle>();

				const auto* texture = handle
					? assetManager.FindAssetContent(*handle)
					: nullptr;

				return texture
					? texture->texture
					: rendering::TextureHandle{};
			},
			parameter);

		if (!result.IsSuccess())
		{
			ReportError(owner, result);
			return false;
		}

		desc.parameters.push_back(std::move(parameter));
	}


	//---------------------------------------------------------------------------------
	// Register or update the material shader if it is not yet registered or changed.
	//---------------------------------------------------------------------------------
	auto shaderHandle = m_previewShaderHandle;
	auto previousShaderHandle = m_previewShaderHandle;

	if (shaderChanged)
	{
		auto registered = renderer.RegisterMaterialShader(shaderDesc);

		if (!registered.result.IsSuccess())
		{
			ReportError(owner, registered.result);
			return false;
		}

		shaderHandle = registered.handle;
	}

	// Set the registered shader handle to the shader
	// material description for the preview material.
	desc.shader = shaderHandle.value();

	//---------------------------------------------------------------------------------
	// Register or update the preview material with the new description.
	//---------------------------------------------------------------------------------
	auto materialHandle = m_previewMaterialHandle;

	if (!materialHandle.has_value())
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
		auto result = renderer.UpdateMaterial(materialHandle.value(), desc);

		if (!result.IsSuccess())
		{
			ReportError(owner, result);
			return false;
		}
	}

	//--------------------------------------------------------------------------------
	// Unregister the previous material shader.
	//--------------------------------------------------------------------------------
	result = renderer.DestroyMaterialShader(previousShaderHandle.value());

	if (!result.IsSuccess())
	{
		ReportError(owner, result);
		return false;
	}

	//--------------------------------------------------------------------------------
	// Update the ecbery state with the new material asset and shader information.
	//--------------------------------------------------------------------------------
	editingState.OverwriteParameterValues(snapshot.parameters);
	m_previewShaderHandle = shaderHandle;
	m_previewMaterialHandle = materialHandle;
	m_lastShaderDesc = shaderDesc;
	m_lastAsset = snapshot;

	return true;

}