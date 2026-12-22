#include "MaterialEditorAssets.h"

#include "Engine/Core/Debug/Debug.h"
#include "Engine/Core/Path/PathManager.h"
#include "Engine/Graphics/RenderData.h"
#include "Engine/Resource/MaterialAsset.h"
#include "Engine/Resource/MetaFile.h"
#include "Engine/Resource/RenderAssetResources.h"

#include <filesystem>
#include <variant>
#include <vector>

namespace
{

rendering::ResourceRegistrationResult<rendering::GeometryHandle> RegisterDefaultMesh(rendering::Renderer& renderer, DefaultMesh meshType)
{
	// Get the default sphere model from the engine's resource system.
	const Model model = GetDefaultModel(meshType);
	const Mesh& mesh = model.front();

	// Convert the sphere mesh vertices to the rendering system's vertex format.
	std::vector<rendering::MeshVertex> vertices;
	vertices.reserve(mesh.vertices.size());

	for (const Vertex& source : mesh.vertices)
	{
		rendering::MeshVertex vertex{};
		vertex.position = source.position;
		vertex.normal = source.normal;
		vertex.uv.x = source.uv.x;
		vertex.uv.y = source.uv.y;
		vertex.tangent = source.tangent;
		vertex.color = source.color;
		vertices.push_back(vertex);
	}

	rendering::GeometryDesc geometry{};
	geometry.vertices = vertices;
	geometry.indices = mesh.indices;

	// Register the sphere geometry with the rendering system.
	return renderer.RegisterGeometry(geometry);
}

rendering::Result DefaultMaterialFailure(const char* message)
{
	rendering::Result result{};
	result.succeeded = false;
	result.message = message;
	return result;
}

rendering::Result RegisterDefaultMaterial(
	rendering::Renderer& renderer,
	const RenderAssetResources& sharedAssets,
	rendering::MaterialHandle& output)
{
	const std::filesystem::path directory = PathManager::Resolve("Editor/Modules/MaterialEditor/assets");
	const std::filesystem::path shaderFile = "DefaultMaterial.hlsl";

	// Load default material asset from the Material Editor's assets directory.
	MaterialAsset asset;
	const auto loaded = LoadMaterialAsset(directory / "DefaultMaterial.material", asset);
	
	if (!loaded.IsSuccess())
	{
		return loaded;
	}

	// Load the shader GUID from the DefaultMaterial.hlsl.meta file.
	const auto shaderGuid = MetaFile::TryLoad((directory / shaderFile).string());

	if (!shaderGuid || *shaderGuid != asset.shader)
	{
		return DefaultMaterialFailure("DefaultMaterial.material: shader GUID does not match DefaultMaterial.hlsl.meta.");
	}

	if (asset.parameters.size() != 1 || asset.parameters.front().name != "BaseTexture")
	{
		return DefaultMaterialFailure("DefaultMaterial.material: expected one BaseTexture parameter.");
	}

	const auto* textureGuid = std::get_if<Guid>(&asset.parameters.front().defaultValue);

	// Share the white texture from the project's asset directory.
	const auto whiteGuid = MetaFile::TryLoad(PathManager::Resolve("asset/texture/white.png"));
	const rendering::TextureHandle white = sharedAssets.White();
	
	if (!textureGuid || !whiteGuid || *textureGuid != *whiteGuid)
	{
		return DefaultMaterialFailure("DefaultMaterial.material: BaseTexture must reference asset/texture/white.png.");
	}
	
	if (white == rendering::TextureHandle{})
	{
		return DefaultMaterialFailure("DefaultMaterial.material: shared white texture is unavailable.");
	}

	// Load the material shader from the Material Editor's assets directory.
	rendering::MaterialShaderDesc shader{};
	const auto shaderLoaded = 
		LoadProjectMaterialShader(
			directory,
			shaderFile,
			*shaderGuid,
			sharedAssets.MeshShaders().materialIncludes,
			shader);
	
	if (!shaderLoaded.IsSuccess())
	{
		return shaderLoaded;
	}

	// Register the material shader with the rendering system.
	const auto shaderRegistration = renderer.RegisterMaterialShader(shader);

	if (!shaderRegistration.result.IsSuccess())
	{
		return shaderRegistration.result;
	}

	rendering::MaterialParameter baseTexture{};
	baseTexture.name = asset.parameters.front().name;
	baseTexture.value = white;

	rendering::ShaderMaterialDesc material{};
	material.shader = shaderRegistration.handle;
	material.renderSettings = asset.renderSettings;
	material.parameters.push_back(baseTexture);
	const auto registration = renderer.RegisterMaterial(material);

	if (registration.result.IsSuccess())
	{
		output = registration.handle;
	}

	return registration.result;
}

}	// namespace

rendering::Result MaterialEditorAssets::LoadMaterialEditorAssets(
	rendering::Renderer& renderer,
	const RenderAssetResources& sharedAssets)
{
	const auto quad = RegisterDefaultMesh(renderer, DefaultMesh::Quad);

	if (!quad.result.IsSuccess())
	{
		return quad.result;
	}

	m_quad = quad.handle;

	const auto sphere = RegisterDefaultMesh(renderer, DefaultMesh::Sphere);

	if (!sphere.result.IsSuccess())
	{
		return sphere.result;
	}

	m_sphere = sphere.handle;

	const auto cube = RegisterDefaultMesh(renderer, DefaultMesh::Cube);

	if (!cube.result.IsSuccess())
	{
		return cube.result;
	}

	m_cube = cube.handle;

	return RegisterDefaultMaterial(renderer, sharedAssets, m_defaultMaterial);
}

void MaterialEditorAssets::Finalize(rendering::Renderer& renderer) noexcept
{
	if (m_defaultMaterial != rendering::MaterialHandle{})
	{
		const auto result = renderer.DestroyMaterial(m_defaultMaterial);

		if (!result.IsSuccess())
		{
			DBG("Material Editor default material destruction: %s", result.message.c_str());
		}

		m_defaultMaterial = {};
	}

	if (m_sphere != rendering::GeometryHandle{})
	{
		const auto result = renderer.DestroyGeometry(m_sphere);

		if (!result.IsSuccess())
		{
			DBG("Material Editor sphere destruction: %s", result.message.c_str());
		}

		m_sphere = {};
	}

	if (m_quad != rendering::GeometryHandle{})
	{
		const auto result = renderer.DestroyGeometry(m_quad);
		if (!result.IsSuccess())
		{
			DBG("Material Editor quad destruction: %s", result.message.c_str());
		}
		m_quad = {};
	}

	if (m_cube != rendering::GeometryHandle{})
	{
		const auto result = renderer.DestroyGeometry(m_cube);
		if (!result.IsSuccess())
		{
			DBG("Material Editor cube destruction: %s", result.message.c_str());
		}
		m_cube = {};
	}
}
