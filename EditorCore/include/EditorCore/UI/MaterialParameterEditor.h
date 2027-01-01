#pragma once

#include "Renderer/DrawTypes.h"
#include "Engine/Core/GUID/Guid.h"
#include "Engine/Resource/MaterialAsset.h"

#include <variant>

class AssetManager;

//--------------------------------------------------------------
// Material Parameter Editor
// Utility functions for editing material parameters in the UI.
//--------------------------------------------------------------

namespace editor::ui
{

bool EditMaterialParameter(
	const char* label,
	MaterialAssetValue& value,
	const AssetManager& assetManager);

}
