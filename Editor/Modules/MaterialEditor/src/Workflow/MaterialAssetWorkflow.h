#pragma once

#include "Core/MaterialEditState.h"
#include "Core/MaterialPreviewState.h"

//----------------------------------------------------------------------
// Material Asset Workflow
// Utility functions for creating, opening, and saving material assets.
//----------------------------------------------------------------------

namespace rendering { class Renderer; }
class AssetManager;

namespace MaterialAssetWorkflow
{
	void NewMaterial(
		MaterialEditState& editingState,
		ShaderSourceEditMode editMode);

	void OpenMaterial(
		rendering::Renderer& renderer,
		AssetManager& assetManager,
		MaterialEditState& editingState,
		MaterialPreviewState& previewState);

	bool SaveMaterial(AssetManager& assetManager, MaterialEditState& editingState);
	bool SaveMaterialAs(AssetManager& assetManager, MaterialEditState& editingState);
}
