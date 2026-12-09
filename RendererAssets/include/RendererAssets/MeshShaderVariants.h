#pragma once

#include "Renderer/Renderer.h"

#include <filesystem>

namespace rendering::assets
{

struct MeshShaderVariants
{
	MaterialShaderHandle lit;
	MaterialShaderHandle unlit;
	MaterialShaderHandle wave;
	VertexFactoryHandle staticMesh;
	VertexFactoryHandle skinnedMesh;
	PassShaderHandle forward;
	PassShaderHandle shadow;
	std::vector<ShaderSource> materialIncludes;
};

Result RegisterMeshShaderVariants(
	Renderer& renderer,
	const std::filesystem::path& sourceDirectory,
	MeshShaderVariants& output);

}