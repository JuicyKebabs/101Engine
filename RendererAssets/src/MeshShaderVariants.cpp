#include "RendererAssets/MeshShaderVariants.h"
#include "RendererAssets/AssetFiles.h"

#include <algorithm>
#include <array>
#include <utility>

namespace rendering::assets
{

Result RegisterMeshShaderVariants(
	Renderer& renderer,
	const std::filesystem::path& sourceDirectory,
	MeshShaderVariants& output)
{
	constexpr std::array files{
		"Common.hlsli", "MeshMaterialInterface.hlsli", "BuiltinMeshSurface.hlsli",
		"MeshPassVertex.hlsli", "MeshLighting.hlsli", "LitMaterial.hlsl", "UnlitMaterial.hlsl",
		"WaveMaterial.hlsl", "StaticMeshVF.hlsli", "SkinnedMeshVF.hlsli",
		"ForwardPass.hlsl", "ShadowPass.hlsl"};

	std::vector<ShaderSource> loaded;
	loaded.reserve(files.size());

	for (const char* file : files)
	{
		std::vector<std::byte> bytes;
		const Result result = LoadShader(sourceDirectory, file, bytes);
		if (!result.IsSuccess())
		{
			return result;
		}
		if (bytes.empty())
		{
			return {false, "Mesh shader source is empty: " + std::string(file)};
		}

		ShaderSource source;
		source.logicalPath = file;
		source.text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
		loaded.push_back(std::move(source));
	}

	const auto getSource =
		[&](const char* name) -> const ShaderSource&
		{
			const auto matches = [name](const ShaderSource& source) { return source.logicalPath == name; };
			return *std::find_if(loaded.begin(), loaded.end(), matches);
		};

	MeshShaderVariants candidate;
	candidate.materialIncludes = {
		getSource("Common.hlsli"),
		getSource("MeshMaterialInterface.hlsli"),
		getSource("BuiltinMeshSurface.hlsli")};

	const auto registerMaterial =
		[&](const char* name, MaterialShaderHandle& handle) -> Result
		{
			MaterialShaderDesc description;
			description.source = getSource(name);
			description.includes = candidate.materialIncludes;

			const auto registered = renderer.RegisterMaterialShader(description);
			handle = registered.handle;
			return registered.result;
		};

	const auto registerFactory = [&](const char* name, std::vector<VertexInputElement> layout,
		VertexFactoryHandle& handle) -> Result
		{
			VertexFactoryDesc description;
			description.source = getSource(name);
			description.inputLayout = std::move(layout);
			description.includes = {getSource("Common.hlsli"), getSource("MeshMaterialInterface.hlsli")};

			const auto registered = renderer.RegisterVertexFactory(description);
			handle = registered.handle;
			return registered.result;
		};

	const auto registerPass =
		[&](const char* name, const char* file, bool shadow,
		PassShaderHandle& handle) -> Result
		{
			PassShaderDesc description;
			description.name = name;
			description.vertex.source = getSource(file);
			description.vertex.entryPoint = L"VSMain";

			PassShaderStageDesc pixel;
			pixel.source = description.vertex.source;
			pixel.entryPoint = L"PSMain";
			description.pixel = std::move(pixel);
			description.includes.push_back(getSource("MeshPassVertex.hlsli"));
			if (shadow)
			{
				description.blend = BlendMode::Opaque;
				description.depth = DepthMode::ReadWrite;
				description.cull = CullMode::None;
			}
			else
			{
				description.includes.push_back(getSource("MeshLighting.hlsli"));
			}

			const auto registered = renderer.RegisterPassShader(description);
			handle = registered.handle;
			return registered.result;
		};

	Result result = registerMaterial("LitMaterial.hlsl", candidate.lit);
	
	if (!result.IsSuccess())
	{
		return result;
	}

	result = registerMaterial("UnlitMaterial.hlsl", candidate.unlit);

	if (!result.IsSuccess())
	{
		return result;
	}

	result = registerMaterial("WaveMaterial.hlsl", candidate.wave);

	if (!result.IsSuccess())
	{
		return result;
	}

	result = registerFactory("StaticMeshVF.hlsli", StandardMeshVertexLayout(), candidate.staticMesh);
	
	if (!result.IsSuccess())
	{
		return result;
	}
	
	result = registerFactory("SkinnedMeshVF.hlsli", SkinnedMeshVertexLayout(), candidate.skinnedMesh);
	
	if (!result.IsSuccess())
	{
		return result;
	}
	
	result = registerPass("Mesh Forward", "ForwardPass.hlsl", false, candidate.forward);
	
	if (!result.IsSuccess())
	{
		return result;
	}
	
	result = registerPass("Mesh Shadow", "ShadowPass.hlsl", true, candidate.shadow);
	
	if (!result.IsSuccess())
	{
		return result;
	}

	output = candidate;
	return {};
}

}