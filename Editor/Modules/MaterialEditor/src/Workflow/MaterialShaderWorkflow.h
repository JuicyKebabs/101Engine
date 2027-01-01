#pragma once

#include "Core/MaterialEditState.h"

#include <filesystem>

class AssetManager;

namespace MaterialShaderWorkflow
{

//----------------------------------------------------------------
// Material shader template.
//----------------------------------------------------------------
static constexpr char MaterialShaderTemplate[] =
R"(
#include "MeshMaterialInterface.hlsli"

#define MATERIAL_PARAMETER();

void EvaluateVertex(inout MaterialVertex vertex)
{
}

float4 EvaluateSurface(SurfaceInput input)
{
    return float4(1.0f, 1.0f, 1.0f, 1.0f);
}

float GetAlphaCutoff()
{
    return 0.0f;
}
)";

// Open the shader source file associated with the currently editing material asset.
// If the shader source is not saved to disk, requires the user to save the editing material asset first.
bool OpenMaterialShaderSource(AssetManager& assetManager, MaterialEditState& editingState);

bool LoadMaterialShaderSource(
	AssetManager& assetManager,
	const Guid& shaderId,
	std::string& output);

bool OnCompileMaterial(AssetManager& assetManager, MaterialEditState& editingState);

}
