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
		rendering::Renderer& renderer,
		AssetManager& assetManager,
		MaterialEditState& editingState,
		MaterialPreviewState& previewState);

	void OpenMaterial(
		rendering::Renderer& renderer,
		AssetManager& assetManager,
		MaterialEditState& editingState,
		MaterialPreviewState& previewState);

	bool SaveMaterial(MaterialEditState& editingState);
	bool SaveMaterialAs(MaterialEditState& editingState);
}
