#pragma once

#include "Core/MaterialPreviewState.h"
#include "Core/MaterialEditState.h"
#include "Engine/Core/GUID/Guid.h"

#include <filesystem>

class AssetManager;

namespace MaterialShaderWorkflow
{
	bool NewMaterialShader(AssetManager& assetManager);
	bool OpenMaterialShader();
	bool OpenMaterialShaderWithPath(const std::filesystem::path& path);

	// Get the handle to the previewd material, and update the
	// MaterialShaderHandle which is referenced by the preview material.
	// Parameters of the previewd material and editing asset are also updated and synchronized.
	// Used when applied shader asset is changed or
	// when the applied shader source is modified (Compile button is pressed). 
	bool UpdatePreviewMaterialShader(
		const Guid& shaderAssetId,
		rendering::Renderer& renderer,
		AssetManager& assetManager,
		MaterialEditState& editingState,
		MaterialPreviewState& previewState);

}
