#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MaterialAsset.h"
#include "RendererAssets/MeshShaderVariants.h"
#include "RendererAssets/ShaderVariantCompiler.h"

#include <exception>
#include <filesystem>
#include <iostream>
#include <unordered_set>

namespace
{

namespace fs = std::filesystem;
namespace assets = rendering::assets;

rendering::Result BakeMaterial(
	const rendering::MaterialShaderDesc& material,
	const assets::MeshShaderDefinitions& shaders,
	const fs::path& outputDirectory,
	bool supportsSkinning)
{
	rendering::ShaderVariantSources sources;
	sources.material = material;
	
	// Bake each vertex factory and pass combination for the material.
	for (const auto* factory : { &shaders.staticMesh, &shaders.skinnedMesh })
	{
		if (factory == &shaders.skinnedMesh && !supportsSkinning)
		{
			continue;
		}

		sources.vertexFactory = *factory;

		for (const auto* pass : { &shaders.forward, &shaders.shadow })
		{
			sources.pass = *pass;
			rendering::Result baked = assets::BakeShaderVariant(sources, outputDirectory);

			if (!baked.IsSuccess())
			{
				return baked;
			}
		}
	}

	return {};
}

rendering::Result BakeProjectMaterials(
	const fs::path& assetRoot,
	const assets::MeshShaderDefinitions& shaders,
	const fs::path& outputDirectory)
{
	AssetManager catalog;
	AssetCatalogError error;

	// Scan the asset directory by using the AssetManager.
	if (!catalog.Initialize(assetRoot.string(), nullptr, nullptr, &error))
	{
		return { false, error.path + ": " + error.message };
	}

	std::unordered_set<Guid> bakedShaders;	// Avoid duplicated baking of the same shader.

	for (const auto& entry : catalog.GetAssetEntries(AssetType::Material))
	{
		// Convert asset file to MaterialAsset.
		MaterialAsset material;
		const rendering::Result loaded =
			LoadMaterialAsset(
				assetRoot / fs::u8path(entry.relativePath),
				material);

		if (!loaded.IsSuccess())
		{
			return loaded;
		}

		// Get the MaterialShader asset referenced by the MaterialAsset.
		const AssetEntry* shader = catalog.GetAssetEntry(material.shader);

		if (!shader || shader->type != AssetType::MaterialShader)
		{
			return { false, entry.relativePath + ": Missing Material Shader " + material.shader.ToString() };
		}

		// Avoid baking the same shader multiple times if multiple materials reference it.
		if (bakedShaders.contains(shader->guid))
		{
			continue;
		}

		// Load shader asset into a MaterialShaderDesc.
		// Path for virtual include file is required to composing and compiling before baking.
		rendering::MaterialShaderDesc source;
		const rendering::Result loadedShader =
			LoadProjectMaterialShader(
				assetRoot,
				fs::u8path(shader->relativePath),
				shader->guid,
				shaders.materialIncludes,
				source);

		if (!loadedShader.IsSuccess())
		{
			return { false, shader->relativePath + ": " + loadedShader.message };
		}

		// Bake the shader variant for the material.
		// Compose this material shader with all vertex factories and passes, and compile the shader variants.
		const rendering::Result baked = BakeMaterial(source, shaders, outputDirectory, true);

		if (!baked.IsSuccess())
		{
			return { false, shader->relativePath + ": " + baked.message };
		}

		bakedShaders.insert(shader->guid);
	}

	return {};
}

rendering::Result BakeDistribution(const fs::path& root)
{
	const fs::path shaderDirectory = root / "shaders";
	const fs::path outputDirectory = shaderDirectory / "PackagedVariants";
	assets::MeshShaderDefinitions shaders;

	// Load built-in shaders from the "MeshVariants" subdirectory of the staged distribution.
	const rendering::Result loaded = assets::LoadMeshShaderDefinitions(shaderDirectory / "MeshVariants", shaders);

	if (!loaded.IsSuccess())
	{
		return loaded;
	}

	// Create directory for baked shader variants.
	if (!fs::create_directory(outputDirectory))
	{
		return { false, "Failed to create directory: " + outputDirectory.string() };
	}

	// Bake built-in materials.
	for (const auto* material : { &shaders.lit, &shaders.unlit, &shaders.wave, &shaders.quad })
	{
		const bool supportsSkinning = material != &shaders.quad;
		const rendering::Result baked = BakeMaterial(*material, shaders, outputDirectory, supportsSkinning);

		if (!baked.IsSuccess())
		{
			return baked;
		}
	}

	// Bake project materials (user-defined materials).
	return BakeProjectMaterials(root / "asset", shaders, outputDirectory);
}

}

// Entry point for the ShaderVariantBaker tool.
// Receive the staged distribution directory as a command-line argument
// and bake all shader variants for built-in and project materials.
int wmain(int argc, wchar_t** argv)
{
	if (argc != 2)
	{
		std::cerr << "Usage: ShaderVariantBaker <staged distribution directory>\n";
		return 1;
	}

	try
	{
		const rendering::Result result = BakeDistribution(std::filesystem::absolute(argv[1]));

		if (result.IsSuccess())
		{
			return 0;
		}

		std::cerr << result.message << '\n';
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
	}

	return 1;
}