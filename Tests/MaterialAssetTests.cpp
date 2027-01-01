#include "Engine/Actor/ActorFactory.h"
#include "Engine/Component/ComponentReflection.h"
#include "Engine/Component/MeshRenderer.h"
#include "Engine/Component/SkinnedMeshRenderer.h"
#include "Engine/Component/SpriteRenderer.h"
#include "Engine/Core/GUID/GuidGenerator.h"
#include "Engine/Graphics/RenderSystem.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MetaFile.h"
#include "Engine/Resource/MaterialAsset.h"
#include "Engine/Resource/RenderAssetResources.h"
#include "Engine/Scene/SceneBase.h"
#include "Engine/UI/Canvas.h"
#include "Engine/UI/UIImage.h"
#include "RendererAssets/ShaderVariantCompiler.h"
#include "nlohmann/json.hpp"

#include <objbase.h>
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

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

fs::path ExtendedFixturePath(fs::path absolute)
{
	absolute.make_preferred();
	const auto& native = absolute.native();
	if (native.starts_with(LR"(\\?\)"))
	{
		return absolute;
	}
	if (native.starts_with(LR"(\\)"))
	{
		return fs::path(LR"(\\?\UNC\)" + native.substr(2));
	}
	return fs::path(LR"(\\?\)" + native);
}

struct TestDirectory
{
	fs::path path;
	~TestDirectory()
	{
		if (!path.empty())
		{
			std::error_code ignored;
			fs::remove_all(ExtendedFixturePath(path), ignored);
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

std::array<std::byte, 4> DrawAndReadCenter(
	rendering::Renderer& renderer, const RenderAssetResources& assets, MaterialHandle material, const LightData& lights)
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
	view.cameraPosition.z = 1.0f;
	view.drawSettings.passShader = assets.MeshShaders().forward;
	RenderObject object;
	object.geometry = assets.Quad();
	object.materialBinding.handle = material;
	object.vertexFactoryBinding.handle = assets.MeshShaders().staticMesh;
	FrameRenderData frame;
	frame.lights = lights;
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
	Check(renderer.DestroyRenderTargetTexture(target.handle));
	return {data.pixels[0], data.pixels[1], data.pixels[2], data.pixels[3]};
}

void VerifyRedMaterial(rendering::Renderer& renderer, const RenderAssetResources& assets, MaterialHandle material)
{
	const LightData noLights;
	const auto pixel = DrawAndReadCenter(renderer, assets, material, noLights);
	const bool red = pixel[0] > std::byte{100} && pixel[1] < std::byte{20} && pixel[2] < std::byte{20};
	Check(red, "The saved BaseColor did not reach the Forward pass.");
}

void VerifySimplePbrSpotLighting(
	rendering::Renderer& renderer, const RenderAssetResources& assets, const MaterialShaderDesc& shaderDescription)
{
	const auto shader = renderer.RegisterMaterialShader(shaderDescription);
	Check(shader.result);

	ShaderMaterialDesc materialDescription;
	materialDescription.shader = shader.handle;
	materialDescription.renderSettings.cull = CullMode::None;
	const Vector4 white{ 1, 1, 1, 1 };
	materialDescription.parameters = {{"BaseColor", white}, {"Metallic", 0.0f}, {"Roughness", 0.7f}};
	const auto material = renderer.RegisterMaterial(materialDescription);
	Check(material.result);

	rendering::DirectionalLight directional;
	directional.lightDirection = { 0, 0, -1, 0 };
	directional.lightColor = { 0, 1, 0, 1 };
	directional.ambient = {};

	SpotLight spot;
	spot.position.z = 1.0f;
	spot.direction.z = -1.0f;
	spot.color.y = 0;
	spot.color.z = 0;
	spot.range = 2.0f;
	spot.intensity = 2.0f;

	LightData lights;
	lights.directionalLight = directional;
	lights.spotLights.push_back(spot);
	const auto pixel = DrawAndReadCenter(renderer, assets, material.handle, lights);
	Check(pixel[0] > std::byte{55} && pixel[1] > std::byte{55} && pixel[2] == std::byte{0},
		"SimplePBR must reflect the red SpotLight and the green directional light.");

	Check(renderer.DestroyMaterial(material.handle));
	Check(renderer.DestroyMaterialShader(shader.handle));
	Check(!renderer.DestroyMaterialShader(shader.handle).IsSuccess(),
		"Destroying the same material shader twice must fail.");
	Check(!renderer.RegisterMaterial(materialDescription).result.IsSuccess(),
		"A destroyed material shader cannot be used for new materials.");
}

template<class MeshComponent>
void VerifyComponentMaterial(SceneBase& scene, const Guid& materialId, const Guid& wrongTypeId)
{
	auto actor = ActorFactory::CreateEmptyActor(Actor::InitDesc(true, TAG_NONE, "Material test"));
	Actor* root = scene.AddRootActor(std::move(actor));
	Check(root != nullptr, "Could not create a Scene Actor.");
	auto* component = root->AddComponent<MeshComponent>();
	Check(component != nullptr, "Could not create a mesh component.");

	nlohmann::json record;
	Check(SerializeReflectedComponent(*component, record, &scene), "Could not serialize the original component.");
	record.erase("materialAssetId");
	Check(component->Deserialize(record), "A legacy component must load without materialAssetId.");
	Check(component->GetDrawMaterial(scene) == MaterialHandle{}, "A legacy component should use its automatic material.");

	record["materialAssetId"] = materialId.ToString();
	Check(component->Deserialize(record), "Could not read materialAssetId from the component record.");
	Check(component->GetDrawMaterial(scene) == MaterialHandle{}, "The pending GUID was acquired before resolution.");
	Check(component->ResolveReferences(scene), "Could not resolve the mesh component references.");
	const auto assigned = component->GetDrawMaterial(scene);
	Check(assigned != MaterialHandle{}, "Resolution did not produce a MaterialHandle.");
	Check(component->GetMaterialAssetReference().IsResolved(), "Resolution status was not recorded.");
	nlohmann::json saved;
	Check(SerializeReflectedComponent(*component, saved, &scene), "Could not save the assigned asset GUID.");
	Check(saved.at("materialAssetId") == record.at("materialAssetId"), "Save did not preserve the MaterialAsset GUID.");

	AssetReferenceValue invalidSelection;
	invalidSelection.guid = wrongTypeId;
	invalidSelection.expectedType = AssetType::Material;
	invalidSelection.resolved = true;
	AssetReference<MaterialAsset> invalid;
	Check(invalid.SetValue(invalidSelection), "Could not construct a stale Inspector selection.");
	Check(!component->TrySetMaterialAssetReference(invalid), "Wrong asset type was accepted.");
	Check(component->GetDrawMaterial(scene) == assigned, "A failed edit replaced the current material.");

	const Guid missing = GuidGenerator::Generate();
	Check(missing.IsValid(), "Could not create a missing asset GUID.");
	record["materialAssetId"] = missing.ToString();
	Check(component->Deserialize(record), "Could not retain the pending missing GUID.");
	Check(component->ResolveReferences(scene), "A missing material should allow automatic drawing.");
	Check(component->GetDrawMaterial(scene) == MaterialHandle{}, "A missing GUID created a drawable handle.");
	Check(SerializeReflectedComponent(*component, saved, &scene), "Could not save the missing reference.");
	Check(saved.at("materialAssetId") == record.at("materialAssetId"), "Fallback discarded the saved GUID.");

	AssetReference<MaterialAsset> automatic;
	Check(component->TrySetMaterialAssetReference(automatic), "Could not clear the material assignment.");
	Check(!component->GetMaterialAssetReference().HasValue(), "Clearing left an authored GUID.");
}

void VerifyQuadComponentExtraction(
	SceneBase& scene, rendering::Renderer& renderer, const RenderAssetResources& assets, const Guid& textureId)
{
	auto canvasActor = ActorFactory::CreateEmptyActor(Actor::InitDesc(true, TAG_NONE, "Test Canvas"));
	Actor* canvas = scene.AddRootActor(std::move(canvasActor));
	Check(canvas != nullptr, "Could not create the Canvas Actor.");
	Check(canvas->AddComponent<Canvas>() != nullptr, "Could not add a screen-space Canvas.");

	auto spriteActor = ActorFactory::CreateEmptyActor(Actor::InitDesc(true, TAG_NONE, "Test Sprite"));
	Actor* spriteOwner = scene.AddChildActor(std::move(spriteActor), canvas->GetHandle());
	Check(spriteOwner != nullptr, "Could not create the Sprite Actor.");
	auto* sprite = spriteOwner->AddComponent<SpriteRenderer>();
	Check(sprite != nullptr, "Could not add SpriteRenderer.");
	Check(sprite->SetTextureAsset(textureId), "Could not set the Sprite texture.");

	auto imageActor = ActorFactory::CreateEmptyActor(Actor::InitDesc(true, TAG_NONE, "Test Image"));
	Actor* imageOwner = scene.AddChildActor(std::move(imageActor), canvas->GetHandle());
	Check(imageOwner != nullptr, "Could not create the UIImage Actor.");
	auto* image = imageOwner->AddComponent<UIImage>();
	Check(image != nullptr, "Could not add UIImage.");
	Check(image->SetTextureAsset(textureId), "Could not set the UIImage texture.");
	scene.PreUpdate(0.0f);

	RenderTargetTextureDesc targetDesc;
	targetDesc.width = 64;
	targetDesc.height = 64;
	const auto target = renderer.CreateRenderTargetTexture(targetDesc);
	Check(target.result);

	RenderSystem* renderSystem = scene.GetRenderSystem();
	FrameRenderData frame;
	RenderViewPolicy policy;
	::DirectionalLight light;
	Check(renderSystem->AppendFrame(frame, target.handle, nullptr, policy, 1, 2, 64, 64, light));

	const auto& records = renderSystem->GetExtractedObjects();
	Check(records.size() == 2, "Expected one draw each for SpriteRenderer and UIImage.");
	const auto checkDraw = [&](const Actor& actor, const char* name)
	{
		const auto record = std::find_if(records.begin(), records.end(), [&](const auto& entry)
		{
			return entry.actorGuid == actor.GetGuid();
		});
		const std::string component = name;
		Check(record != records.end(), component + " did not submit a draw.");
		const auto& object = frame.objects.at(record->objectIndex);
		Check(object.geometry == assets.Quad(), component + " did not submit the built-in Quad.");
		Check(object.vertexFactoryBinding.handle == assets.MeshShaders().staticMesh,
			component + " did not submit the static Vertex Factory.");
		Check(object.materialBinding.handle != MaterialHandle{}, component + " did not submit its MaterialHandle.");
	};
	checkDraw(*spriteOwner, "SpriteRenderer");
	checkDraw(*imageOwner, "UIImage");
	Check(renderer.DestroyRenderTargetTexture(target.handle));
}

ShaderVariantBytecodeProvider PreparePackagedMaterialReader(
	const assets::MeshShaderDefinitions& definitions, const fs::path& root,
	const Guid& shaderId, const MaterialShaderDesc& simplePbr)
{
	ShaderVariantSources variant;
	Check(LoadProjectMaterialShader(root, "Moved/Unlit.hlsl", shaderId,
		definitions.materialIncludes, variant.material));
	variant.vertexFactory = definitions.staticMesh;
	variant.pass = definitions.forward;
	const auto pixel = variant.pass.pixel;
	variant.pass.pixel.reset();

	const fs::path directory = root / "PackagedVariants";
	Check(fs::create_directory(directory), "Could not create the package fixture directory.");
	auto reader = assets::MakePackagedShaderVariantReader(directory);
	const auto missing = reader(variant);
	Check(!missing.result.IsSuccess() && missing.result.message.find(shaderId.ToString()) != std::string::npos,
		"The missing-bytecode diagnostic must identify the project Material Shader.");

	Check(assets::BakeShaderVariant(variant, directory));
	const auto vertexOnly = reader(variant);
	Check(vertexOnly.result);
	Check(!vertexOnly.vertex.empty() && vertexOnly.pixel.empty(), "Expected only the baked vertex stage.");

	{
		TestDirectory longPackage{root.parent_path() / (root.filename().wstring() + L"-long-package")};
		const fs::path longDirectory = longPackage.path / std::wstring(100, L'a') / std::wstring(100, L'b');
		Check(longDirectory.native().size() > 260, "The package fixture must exceed MAX_PATH.");
		Check(assets::BakeShaderVariant(variant, longDirectory));
		const auto longPathReader = assets::MakePackagedShaderVariantReader(longDirectory);
		const auto longPathVertex = longPathReader(variant);
		Check(longPathVertex.result);
		Check(longPathVertex.vertex == vertexOnly.vertex && longPathVertex.pixel.empty(),
			"The packaged reader changed the bytecode read from a long path.");
	}

	const auto stage = fs::directory_iterator(ExtendedFixturePath(directory));
	Check(stage != fs::directory_iterator{}, "The baker did not write a stage file.");
	{
		std::fstream file(stage->path(), std::ios::binary | std::ios::in | std::ios::out);
		file.seekg(-1, std::ios::end);
		const int lastByte = file.get();
		Check(lastByte != std::char_traits<char>::eof(), "Could not read the last byte of the stage file.");
		file.seekp(-1, std::ios::end);
		file.put(static_cast<char>(lastByte ^ 1));
		file.flush();
		Check(static_cast<bool>(file), "Could not corrupt the stage payload.");
	}
	const auto corrupted = reader(variant);
	Check(!corrupted.result.IsSuccess() && corrupted.vertex.empty(),
		"The packaged reader accepted a stage with a corrupted DXIL payload.");

	variant.pass.pixel = pixel;
	Check(assets::BakeShaderVariant(variant, directory));
	auto changedVariant = variant;
	changedVariant.material.source.text += "\n// New Material Shader revision.\n";
	Check(!reader(changedVariant).result.IsSuccess(), "A stale stage was reused after changing the source.");

	variant.material = definitions.quad;
	Check(assets::BakeShaderVariant(variant, directory));
	variant.material = simplePbr;
	Check(assets::BakeShaderVariant(variant, directory));
	return reader;
}

void TestMaterialAsset(const fs::path& shaders, const fs::path& whiteTexture, bool packaged)
{
	const Guid testId = GuidGenerator::Generate();
	Check(testId.IsValid(), "Could not create test GUID.");
	const auto root = fs::temp_directory_path() / ("101MaterialAsset-" + testId.ToString());
	Check(fs::create_directory(root), "Could not create test directory.");
	TestDirectory directory;
	directory.path = root;
	fs::copy_file(shaders / "MeshVariants/UnlitMaterial.hlsl", directory.path / "Unlit.hlsl");
	fs::copy_file(whiteTexture, directory.path / "White.png");
	Check(MetaFile::Save((root / "Unlit.hlsl").string(), GuidGenerator::Generate(),
		MetaFile::WriteMode::CreateNew, "MaterialShader"), "Write shader fixture metadata.");
	Check(MetaFile::Save((root / "White.png").string(), GuidGenerator::Generate()),
		"Write texture fixture metadata.");

	const auto materialPath = directory.path / "Red.material";
	Guid materialId;
	Guid shaderId;
	Guid textureId;
	AssetCatalogError error;
	{
		AssetManager catalog;
		Check(catalog.Initialize(directory.path.string(), nullptr, nullptr, &error), error.message);
		const auto* shader = catalog.GetAssetEntryByPath("Unlit.hlsl");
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
		Check(MetaFile::Save(materialPath.string(), GuidGenerator::Generate()),
			"Write material fixture metadata.");
		Check(catalog.Refresh(&error), error.message);
		const auto* material = catalog.GetAssetEntryByPath("Red.material");
		Check(material && material->type == AssetType::Material, "Expected a MaterialAsset in the catalog.");
		materialId = material->guid;
	}

	fs::create_directory(directory.path / "Moved");
	MoveAssetWithMetadata(directory.path / "Unlit.hlsl", directory.path / "Moved/Unlit.hlsl");
	MoveAssetWithMetadata(directory.path / "White.png", directory.path / "Moved/White.png");
	MaterialAsset loaded;
	Check(LoadMaterialAsset(materialPath, loaded));
	Check(loaded.shader == shaderId, "Shader GUID changed after reopening the asset.");
	Check(loaded.renderSettings.cull == CullMode::None, "Cull setting changed after reopening the asset.");
	Check(loaded.parameters.size() == 5, "Parameter count changed after reopening the asset.");
	const auto& color = std::get<Vector4>(loaded.parameters.front().defaultValue);
	Check(color.x == 1.0f && color.y == 0.0f && color.z == 0.0f, "Float4 changed after reopening the asset.");
	Check(std::get<Guid>(loaded.parameters.back().defaultValue) == textureId, "Texture GUID changed after reopening the asset.");

	assets::MeshShaderDefinitions definitions;
	Check(assets::LoadMeshShaderDefinitions(shaders / "MeshVariants", definitions));
	MaterialShaderDesc simplePbr;
	const fs::path assetRoot = whiteTexture.parent_path().parent_path();
	Check(LoadProjectMaterialShader(assetRoot, "materials/SimplePBR.hlsl", GuidGenerator::Generate(),
		definitions.materialIncludes, simplePbr));

	rendering::Renderer renderer;
	RendererConfiguration configuration;
	if (packaged)
	{
		configuration.shaderVariantBytecode = PreparePackagedMaterialReader(definitions, directory.path, shaderId, simplePbr);
	}
	else
	{
		configuration.shaderVariantBytecode = assets::MakeShaderVariantCompiler({});
	}
	Check(renderer.Initialize(configuration));
	RenderAssetResources renderAssets;
	Check(renderAssets.Initialize(renderer, shaders), "Could not initialize built-in render assets.");
	AssetManager catalog;
	Check(catalog.Initialize(directory.path.string(), &renderer, &renderAssets, &error), error.message);
	const auto* movedShader = catalog.GetAssetEntry(shaderId);
	const auto* movedTexture = catalog.GetAssetEntry(textureId);
	Check(movedShader && movedShader->relativePath == "Moved/Unlit.hlsl", "Shader GUID did not follow the move.");
	Check(movedTexture && movedTexture->relativePath == "Moved/White.png", "Texture GUID did not follow the move.");
	const auto* reopenedMaterial = catalog.GetAssetEntry(materialId);
	Check(reopenedMaterial && reopenedMaterial->relativePath == "Red.material", "Material GUID changed after reopening the catalog.");
	EngineContext context;
	context.pAssetManager = &catalog;
	context.pRenderer = &renderer;
	context.pRenderAssets = &renderAssets;
	SceneBase scene;
	scene.Initialize(context);
	const auto material = catalog.LoadAsset(materialId);
	Check(material.result);
	const auto materialAssetHandle = material.GetHandle<MaterialAssetHandle>();
	const auto* materialContent = materialAssetHandle ? catalog.FindAssetContent(*materialAssetHandle) : nullptr;
	Check(materialContent != nullptr, "Expected a registered material asset.");
	const auto materialHandle = materialContent->handle;
	VerifyRedMaterial(renderer, renderAssets, materialHandle);

	ShaderMaterialDesc runtimeDescription;
	Check(renderer.GetMaterialDesc(materialHandle, runtimeDescription));
	const auto runtimeMaterial = catalog.RegisterMaterialAsset(runtimeDescription);
	Check(runtimeMaterial.result);
	const auto runtimeHandle = runtimeMaterial.GetHandle<MaterialAssetHandle>();
	Check(runtimeHandle && catalog.FindAssetContent(*runtimeHandle),
		"Expected a registered GUID-less material.");
	Check(!catalog.DestroyMaterialAsset(*materialAssetHandle).IsSuccess(),
		"A file-backed material must use GUID-based unload.");
	Check(catalog.DestroyMaterialAsset(*runtimeHandle));
	Check(!catalog.FindAssetContent(*runtimeHandle), "Runtime material handle must become stale.");
	VerifySimplePbrSpotLighting(renderer, renderAssets, simplePbr);

	VerifyComponentMaterial<MeshRenderer>(scene, materialId, shaderId);
	VerifyComponentMaterial<SkinnedMeshRenderer>(scene, materialId, shaderId);
	VerifyQuadComponentExtraction(scene, renderer, renderAssets, textureId);

	loaded.parameters.back().defaultValue = shaderId;
	const auto wrongTexturePath = directory.path / "WrongTexture.material";
	Check(SaveMaterialAsset(wrongTexturePath, loaded));
	Check(MetaFile::Save(wrongTexturePath.string(), GuidGenerator::Generate()),
		"Write metadata for the material with an invalid texture reference.");
	Check(catalog.Refresh(&error), error.message);
	const auto* wrongTextureEntry = catalog.GetAssetEntryByPath("WrongTexture.material");
	Check(wrongTextureEntry != nullptr, "Expected the invalid material in the catalog.");
	const auto wrongTexture = catalog.LoadAsset(wrongTextureEntry->guid);
	Check(!wrongTexture.result.IsSuccess() && !wrongTexture.handle,
		"Expected rejection of a Texture GUID pointing at a Shader.");
	Check(wrongTexture.result.message.find(shaderId.ToString()) != std::string::npos,
		"The diagnostic should identify the invalid reference.");
	VerifyRedMaterial(renderer, renderAssets, materialHandle);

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
		Check(argc == 3 || argc == 4, "Pass the shader directory, white texture fixture, and optional --package.");
		const bool packaged = argc == 4;
		Check(!packaged || std::wstring_view(argv[3]) == L"--package", "Expected --package.");
		Check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)), "Could not initialize COM for texture decoding.");
		struct ComScope
		{
			~ComScope() { CoUninitialize(); }
		} com;
		TestMaterialAsset(argv[1], argv[2], packaged);
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
