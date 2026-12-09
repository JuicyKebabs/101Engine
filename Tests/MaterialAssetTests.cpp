#include "Engine/Core/GUID/GuidGenerator.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MaterialAsset.h"
#include "Engine/Resource/RenderAssetResources.h"
#include "Engine/Scene/SceneBase.h"
#include "RendererAssets/ShaderVariantCompiler.h"
#include "nlohmann/json.hpp"

#include <objbase.h>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace
{
namespace fs = std::filesystem;
using namespace rendering;

void Check(bool condition, const std::string& message)
{
	if (!condition)
	{
		throw std::runtime_error(message);
	}
}

void Check(const Result& result)
{
	Check(result.IsSuccess(), result.message);
}

struct TestDirectory
{
	fs::path path;
	~TestDirectory()
	{
		if (!path.empty())
		{
			std::error_code ignored;
			fs::remove_all(path, ignored);
		}
	}
};

void MoveAssetWithMetadata(const fs::path& before, const fs::path& after)
{
	fs::rename(before, after);
	fs::path oldSidecar = before;
	oldSidecar += ".meta";
	fs::path newSidecar = after;
	newSidecar += ".meta";
	fs::rename(oldSidecar, newSidecar);
}

void AddParameter(MaterialAsset& material, const char* name, const MaterialAssetValue& value)
{
	MaterialAssetParameter parameter;
	parameter.name = name;
	parameter.defaultValue = value;
	material.parameters.push_back(std::move(parameter));
}

void DrawAndReadCenter(rendering::Renderer& renderer, const RenderAssetResources& assets, MaterialHandle material)
{
	RenderTargetTextureDesc targetDescription;
	targetDescription.width = 64;
	targetDescription.height = 64;
	const auto target = renderer.CreateRenderTargetTexture(targetDescription);
	Check(target.result);

	RenderTargetTextureInfo targetInfo;
	Check(renderer.GetRenderTargetTextureInfo(target.handle, targetInfo));
	TextureReadbackDesc request;
	request.sourceTexture = target.handle;
	request.expectedSourceRevision = targetInfo.revision;
	request.region.x = 32;
	request.region.y = 32;
	request.region.width = 1;
	request.region.height = 1;
	request.timing = ReadbackTiming::AfterRendering;
	const auto readback = renderer.RequestTextureReadback(request);
	Check(readback.status);

	RenderView view;
	view.id = 1;
	view.output = target.handle;
	view.drawSettings.passShader = assets.MeshShaders().forward;
	RenderObject object;
	object.geometry = assets.Quad();
	object.materialBinding.handle = material;
	object.vertexFactoryBinding.handle = assets.MeshShaders().staticMesh;
	FrameRenderData frame;
	frame.views.push_back(view);
	frame.objects.push_back(object);
	Check(renderer.SubmitFrameRenderData(std::move(frame)));
	const auto rendered = renderer.Render();
	Check(rendered.status);
	if (!rendered.diagnostics.empty())
	{
		throw std::runtime_error(rendered.diagnostics.front().message);
	}

	TextureReadbackData data;
	const auto polled = renderer.TryTakeTextureReadback(readback.handle, data);
	Check(polled.error);
	Check(polled.state == ReadbackState::Ready && data.pixels.size() >= 4, "Expected one color pixel.");
	const bool red = data.pixels[0] > std::byte{100} && data.pixels[1] < std::byte{20} && data.pixels[2] < std::byte{20};
	Check(red, "The saved BaseColor did not reach the Forward pass.");
	Check(renderer.DestroyRenderTargetTexture(target.handle));
}

void TestMaterialAsset(const fs::path& shaders, const fs::path& whiteTexture)
{
	const Guid testId = GuidGenerator::Generate();
	Check(testId.IsValid(), "Could not create test GUID.");
	const auto root = fs::temp_directory_path() / ("101MaterialAsset-" + testId.ToString());
	Check(fs::create_directory(root), "Could not create test directory.");
	TestDirectory directory;
	directory.path = root;
	fs::copy_file(shaders / "MeshVariants/UnlitMaterial.hlsl", directory.path / "Unlit.matshader");
	fs::copy_file(whiteTexture, directory.path / "White.png");

	const auto materialPath = directory.path / "Red.material";
	Guid materialId;
	Guid shaderId;
	Guid textureId;
	AssetCatalogError error;
	{
		AssetManager catalog;
		Check(catalog.Initialize(directory.path.string(), nullptr, nullptr, &error), error.message);
		const auto* shader = catalog.GetAssetEntryByPath("Unlit.matshader");
		const auto* texture = catalog.GetAssetEntryByPath("White.png");
		Check(shader && shader->type == AssetType::MaterialShader, "Expected a Material Shader in the catalog.");
		Check(texture && texture->type == AssetType::Texture, "Expected a Texture in the catalog.");
		shaderId = shader->guid;
		textureId = texture->guid;

		MaterialAsset asset;
		asset.shader = shaderId;
		asset.renderSettings.cull = CullMode::None;
		const Vector4 red(1.0f, 0.0f, 0.0f, 1.0f);
		const Vector4 identity(1.0f, 1.0f, 0.0f, 0.0f);
		AddParameter(asset, "BaseColor", red);
		AddParameter(asset, "UVTransform", identity);
		AddParameter(asset, "LocalQuadTransform", identity);
		AddParameter(asset, "AlphaCutoff", 0.0f);
		AddParameter(asset, "BaseTexture", textureId);
		Check(SaveMaterialAsset(materialPath, asset));
		Check(catalog.Refresh(&error), error.message);
		const auto* material = catalog.GetAssetEntryByPath("Red.material");
		Check(material && material->type == AssetType::Material, "Expected a MaterialAsset in the catalog.");
		materialId = material->guid;
	}

	fs::create_directory(directory.path / "Moved");
	MoveAssetWithMetadata(directory.path / "Unlit.matshader", directory.path / "Moved/Unlit.matshader");
	MoveAssetWithMetadata(directory.path / "White.png", directory.path / "Moved/White.png");
	MaterialAsset loaded;
	Check(LoadMaterialAsset(materialPath, loaded));
	Check(loaded.shader == shaderId, "Shader GUID changed after reopening the asset.");
	Check(loaded.renderSettings.cull == CullMode::None, "Cull setting changed after reopening the asset.");
	Check(loaded.parameters.size() == 5, "Parameter count changed after reopening the asset.");
	const auto& color = std::get<Vector4>(loaded.parameters.front().defaultValue);
	Check(color.x == 1.0f && color.y == 0.0f && color.z == 0.0f, "Float4 changed after reopening the asset.");
	Check(std::get<Guid>(loaded.parameters.back().defaultValue) == textureId, "Texture GUID changed after reopening the asset.");

	rendering::Renderer renderer;
	RendererConfiguration configuration;
	configuration.shaderVariantBytecode = assets::MakeShaderVariantCompiler({});
	Check(renderer.Initialize(configuration));
	RenderAssetResources renderAssets;
	Check(renderAssets.Initialize(renderer, shaders), "Could not initialize built-in render assets.");
	AssetManager catalog;
	Check(catalog.Initialize(directory.path.string(), &renderer, &renderAssets, &error), error.message);
	const auto* movedShader = catalog.GetAssetEntry(shaderId);
	const auto* movedTexture = catalog.GetAssetEntry(textureId);
	Check(movedShader && movedShader->relativePath == "Moved/Unlit.matshader", "Shader GUID did not follow the move.");
	Check(movedTexture && movedTexture->relativePath == "Moved/White.png", "Texture GUID did not follow the move.");
	const auto* reopenedMaterial = catalog.GetAssetEntry(materialId);
	Check(reopenedMaterial && reopenedMaterial->relativePath == "Red.material", "Material GUID changed after reopening the catalog.");
	EngineContext context;
	context.pAssetManager = &catalog;
	SceneBase scene;
	scene.Initialize(context);
	const auto material = catalog.RegisterSceneMaterialAsset(scene, materialId);
	Check(material.result);
	DrawAndReadCenter(renderer, renderAssets, material.handle);

	loaded.parameters.back().defaultValue = shaderId;
	Check(SaveMaterialAsset(materialPath, loaded));
	const auto wrongTexture = catalog.RegisterSceneMaterialAsset(scene, materialId);
	Check(!wrongTexture.result.IsSuccess() && wrongTexture.handle == MaterialHandle{},
		"Expected rejection of a Texture GUID pointing at a Shader.");
	Check(wrongTexture.result.message.find(shaderId.ToString()) != std::string::npos,
		"The diagnostic should identify the invalid reference.");
	DrawAndReadCenter(renderer, renderAssets, material.handle);

	// A Float4 needs four numbers, and a failing load must leave the last value intact.
	const auto invalidPath = directory.path / "Invalid.material";
	{
		std::ifstream saved(materialPath);
		auto invalidValue = nlohmann::json::parse(saved);
		invalidValue.at("parameters").at(0).at("default") = nlohmann::json::array({1, 0, 0});
		std::ofstream invalid(invalidPath);
		invalid << invalidValue;
		Check(static_cast<bool>(invalid), "Failed to write the malformed Float4 fixture.");
	}
	const auto wrongValue = LoadMaterialAsset(invalidPath, loaded);
	Check(!wrongValue.IsSuccess() && wrongValue.message.find("BaseColor") != std::string::npos,
		"Expected a diagnostic for the malformed Float4.");

	{
		std::ofstream invalid(invalidPath);
		invalid << R"({"version":2})";
	}
	const auto invalid = LoadMaterialAsset(invalidPath, loaded);
	Check(!invalid.IsSuccess() && invalid.message.find("version") != std::string::npos,
		"Expected an unsupported version diagnostic.");
	Check(loaded.shader == shaderId && loaded.parameters.size() == 5, "Failed load changed its output.");
}
}

int wmain(int argc, wchar_t** argv)
{
	try
	{
		Check(argc == 3, "Pass the runtime shader directory and white texture fixture.");
		Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)), "Could not initialize COM for texture decoding.");
		struct ComScope
		{
			~ComScope() { CoUninitialize(); }
		} com;
		TestMaterialAsset(argv[1], argv[2]);
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
