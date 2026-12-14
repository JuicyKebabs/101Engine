#include "EditorSelectionPassShaders.h"
#include "RendererAssets/AssetFiles.h"

#include <utility>

namespace
{

rendering::Result LoadShaderSource(
	const std::filesystem::path& directory,
	const char* fileName,
	rendering::ShaderSource& output)
{
	std::vector<std::byte> bytes;
	const auto loaded = rendering::assets::LoadShader(directory, fileName, bytes);

	if (!loaded.IsSuccess())
	{
		return loaded;
	}

	if (bytes.empty())
	{
		return { false, "LoadShaderSource: Shader source is empty." + std::string(fileName) };
	}

	output.logicalPath = fileName;
	output.text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());

	return {};
}

}

rendering::Result RegisterEditorSelectionPassShaders(
	rendering::Renderer& renderer,
	const std::filesystem::path& editorShaderDirectory,
	const std::filesystem::path& meshShaderDirectory,
	EditorSelectionPassShaders& output)
{
	rendering::PassShaderDesc desc;
	auto loaded = LoadShaderSource(editorShaderDirectory, "EditorMeshSelection.hlsl", desc.vertex.source);

	if (!loaded.IsSuccess())
	{
		return loaded;
	}

	desc.vertex.entryPoint = L"VSMain";

	rendering::ShaderSource meshvertex;
	loaded = LoadShaderSource(meshShaderDirectory, "MeshPassVertex.hlsli", meshvertex);

	if (!loaded.IsSuccess())
	{
		return loaded;
	}

	rendering::ShaderSource selectionId;
	loaded = LoadShaderSource(editorShaderDirectory, "EditorSelectionId.hlsli", selectionId);

	if (!loaded.IsSuccess())
	{
		return loaded;
	}

	desc.includes.push_back(std::move(meshvertex));
	desc.includes.push_back(std::move(selectionId));

	rendering::PassShaderStageDesc pixelDesc;
	pixelDesc.source = desc.vertex.source;
	pixelDesc.entryPoint = L"PickingPS";

	desc.pixel = std::move(pixelDesc);
	desc.name = "Editor Picking";
	desc.blend = rendering::BlendMode::Opaque;
	desc.depth = rendering::DepthMode::ReadOnly;

	const auto picking = renderer.RegisterPassShader(desc);

	if (!picking.result.IsSuccess())
	{
		return picking.result;
	}

	desc.name = "Editor Selection Mask";
	desc.pixel->entryPoint = L"SelectionMaskPS";
	desc.depth = rendering::DepthMode::Disabled;
	const auto mask = renderer.RegisterPassShader(desc);

	if (!mask.result.IsSuccess())
	{
		return mask.result;
	}

	output.picking = picking.handle;
	output.mask = mask.handle;

	return {};
}
