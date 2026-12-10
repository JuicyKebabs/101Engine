#include "RendererAssets/MeshShaderVariants.h"
#include "RendererAssets/AssetFiles.h"

#include <algorithm>
#include <array>
#include <utility>

namespace rendering::assets
{

Result LoadMeshShaderDefinitions(
	const std::filesystem::path& sourceDirectory,
	MeshShaderDefinitions& output)
{
	constexpr std::array files{
		"Common.hlsli", "MeshMaterialInterface.hlsli", "BuiltinMeshSurface.hlsli",
		"MeshPassVertex.hlsli", "MeshLighting.hlsli", "LitMaterial.hlsl", "UnlitMaterial.hlsl",
		"QuadMaterial.hlsl", "WaveMaterial.hlsl", "StaticMeshVF.hlsli", "SkinnedMeshVF.hlsli",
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

	MeshShaderDefinitions candidate;
	candidate.materialIncludes = {
		getSource("Common.hlsli"),
		getSource("MeshMaterialInterface.hlsli"),
		getSource("BuiltinMeshSurface.hlsli")};

	const auto makeMaterial =
		[&](const char* name, const char* include = nullptr)
		{
			MaterialShaderDesc description;
			description.source = getSource(name);
			description.includes = candidate.materialIncludes;

			if (include)
			{
				description.includes.push_back(getSource(include));
			}

			return description;
		};

	const auto makeFactory =
		[&](const char* name, std::vector<VertexInputElement> layout)
		{
			VertexFactoryDesc description;
			description.source = getSource(name);
			description.inputLayout = std::move(layout);
			description.includes = {getSource("Common.hlsli"), getSource("MeshMaterialInterface.hlsli")};

			return description;
		};

	const auto makePass =
		[&](const char* name, const char* file, bool shadow)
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

			return description;
		};

	candidate.lit = makeMaterial("LitMaterial.hlsl");
	candidate.unlit = makeMaterial("UnlitMaterial.hlsl");
	candidate.quad = makeMaterial("QuadMaterial.hlsl", "UnlitMaterial.hlsl");
	candidate.wave = makeMaterial("WaveMaterial.hlsl");
	candidate.staticMesh = makeFactory("StaticMeshVF.hlsli", StandardMeshVertexLayout());
	candidate.skinnedMesh = makeFactory("SkinnedMeshVF.hlsli", SkinnedMeshVertexLayout());
	candidate.forward = makePass("Mesh Forward", "ForwardPass.hlsl", false);
	candidate.shadow = makePass("Mesh Shadow", "ShadowPass.hlsl", true);

	output = std::move(candidate);
	return {};
}
	
Result RegisterMeshShaderVariants(
	Renderer & renderer,
	const std::filesystem::path & sourceDirectory,
	MeshShaderVariants & output)
{
	MeshShaderDefinitions definitions;
	Result result = LoadMeshShaderDefinitions(sourceDirectory, definitions);

	if (!result.IsSuccess())
	{
		return result;
	}

	MeshShaderVariants candidate;
	
	const auto registerDefinition = [&](auto registerShader, const auto& description, auto& handle)
	{
		const auto registered = (renderer.*registerShader)(description);
		handle = registered.handle;
		return registered.result;
	};

	result = registerDefinition(&Renderer::RegisterMaterialShader, definitions.lit, candidate.lit);

	if (!result.IsSuccess())
	{
		return result;
	}

	result = registerDefinition(&Renderer::RegisterMaterialShader, definitions.unlit, candidate.unlit);

	if (!result.IsSuccess())
	{
		return result;
	}

	result = registerDefinition(&Renderer::RegisterMaterialShader, definitions.quad, candidate.quad);

	if (!result.IsSuccess())
	{
		return result;
	}

	result = registerDefinition(&Renderer::RegisterMaterialShader, definitions.wave, candidate.wave);

	if (!result.IsSuccess())
	{
		return result;
	}

	result = registerDefinition(&Renderer::RegisterVertexFactory, definitions.staticMesh, candidate.staticMesh);

	if (!result.IsSuccess())
	{
		return result;
	}
	
	result = registerDefinition(&Renderer::RegisterVertexFactory, definitions.skinnedMesh, candidate.skinnedMesh);

	if (!result.IsSuccess())
	{
		return result;
	}
	
	result = registerDefinition(&Renderer::RegisterPassShader, definitions.forward, candidate.forward);

	if (!result.IsSuccess())
	{
		return result;
	}
	
	result = registerDefinition(&Renderer::RegisterPassShader, definitions.shadow, candidate.shadow);

	if (!result.IsSuccess())
	{
		return result;
	}

	candidate.materialIncludes = std::move(definitions.materialIncludes);
	output = std::move(candidate);

	return {};
}

}