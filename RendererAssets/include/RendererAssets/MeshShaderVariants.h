#pragma once

#include "Renderer/Renderer.h"

#include <filesystem>

namespace rendering::assets
{

struct MeshShaderDefinitions
{
	MaterialShaderDesc lit;
	MaterialShaderDesc unlit;
	MaterialShaderDesc quad;
	MaterialShaderDesc wave;
	VertexFactoryDesc staticMesh;
	VertexFactoryDesc skinnedMesh;
	PassShaderDesc forward;
	PassShaderDesc shadow;
	std::vector<ShaderSource> materialIncludes;
};

Result LoadMeshShaderDefinitions(
	const std::filesystem::path & sourceDirectory,
	MeshShaderDefinitions& output);

struct MeshShaderVariants
{
	MaterialShaderHandle lit;
	MaterialShaderHandle unlit;
	MaterialShaderHandle quad;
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