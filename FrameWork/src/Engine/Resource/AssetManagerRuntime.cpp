#include "AssetManager.h"
#include "BuiltinMeshAssets.h"
#include "MaterialAsset.h"
#include "RenderAssetResources.h"
#include "Engine/Graphics/RenderData.h"
#include "Renderer/Renderer.h"

#include <algorithm>
#include <type_traits>
#include <utility>

namespace
{
namespace fs = std::filesystem;

AssetLoadResult Fail(std::string message)
{
	rendering::Result result;
	result.succeeded = false;
	result.message = std::move(message);
	return {std::move(result), std::nullopt};
}

template<class T>
void Include(std::vector<T>& values, const T& value)
{
	if (std::find(values.begin(), values.end(), value) == values.end())
	{
		values.push_back(value);
	}
}

std::string PathKey(const fs::path& path)
{
	const auto utf8 = path.lexically_normal().generic_u8string();
	return {reinterpret_cast<const char*>(utf8.data()), utf8.size()};
}

// Receive the registtering function and the releasing function for the asset.
// Process the registration and ensure that the asset is releasedif the registration fails with given functions.
template<class Register, class Release>
AssetLoadResult RegisterOwned(Register registerContent, Release releaseResource)
{
	AssetLoadResult result;

	try
	{
		result = registerContent();
	}
	catch (...)
	{
		releaseResource();
		throw;
	}

	if (!result.result.IsSuccess())
	{
		releaseResource();
	}

	return result;
}

// RAII guard to ensure that an asset is removed
struct GeometryBatch
{
	rendering::Renderer& renderer;
	std::vector<rendering::GeometryHandle> handles;
	bool committed = false;

	~GeometryBatch()
	{
		if (!committed)
		{
			for (auto handle : handles)
			{
				(void)renderer.DestroyGeometry(handle);
			}
		}
	}

	auto Register(const rendering::GeometryDesc& description)
	{
		auto result = renderer.RegisterGeometry(description);

		if (result.result.IsSuccess())
		{
			handles.push_back(result.handle);
		}

		return result;
	}
};

rendering::Result UnloadFailure(std::string message)
{
	rendering::Result result;
	result.succeeded = false;
	result.message = std::move(message);
	return result;
}

// Receive the loaded asset handle and ensure that it is registered in the AssetManager.
// Content is for identifying the registry type.
// Release is a function that releases the loaded asset.
template<class Handle, class Content, class Release>
rendering::Result ReleaseRegisteredAsset(
	AssetRegistry<Handle, Content>& registry,
	Handle handle,
	Release release)
{
	const auto* content = registry.Find(handle);

	if (!content)
	{
		return UnloadFailure("Asset handle is no longer registered.");
	}

	// Release the asset with the given release function.
	auto result = release(*content);

	if (!result.IsSuccess())
	{
		return result;
	}

	return registry.Destroy(handle);
}

}

AssetLoadResult AssetManager::LoadTextureAsset(const Guid& guid)
{
	return RegisterTextureAsset(fs::u8path(GetAssetEntry(guid)->relativePath));
}

AssetLoadResult AssetManager::RegisterTextureAsset(const fs::path& file)
{
	if (!m_renderer)
	{
		return Fail("Renderer is unavailable.");
	}

	rendering::assets::TextureData decoded;
	auto decodedResult = rendering::assets::LoadTexture(fs::absolute(m_assetRoot), file, decoded);
	
	if (!decodedResult.IsSuccess())
	{
		return {std::move(decodedResult), std::nullopt};
	}

	std::vector<rendering::TextureMipDesc> mipViews;
	rendering::TextureDesc description;

	decoded.Description(description, mipViews);
	auto texture = m_renderer->RegisterTexture(description);

	if (!texture.result.IsSuccess())
	{
		return {std::move(texture.result), std::nullopt};
	}

	return RegisterOwned(
		[&] { return m_textures.Register(TextureContent{texture.handle}); },
		[&] { (void)m_renderer->DestroyTexture(texture.handle); });
}

AssetLoadResult AssetManager::LoadUncataloguedTexture(const std::string& pathKey)
{
	auto [slot, inserted] = m_dependencyTextures.try_emplace(pathKey);

	if (!inserted && m_textures.Find(slot->second))
	{
		return {{}, AssetHandle{slot->second}};
	}

	try
	{
		auto loaded = RegisterTextureAsset(fs::u8path(pathKey));

		if (loaded.result.IsSuccess())
		{
			slot->second = std::get<TextureAssetHandle>(*loaded.handle);
		}
		else
		{
			m_dependencyTextures.erase(slot);
		}

		return loaded;
	}
	catch (...)
	{
		m_dependencyTextures.erase(slot);
		throw;
	}
}

AssetLoadResult AssetManager::LoadModelAsset(const Guid& guid)
{
	if (!m_renderer)
	{
		return Fail("Renderer is unavailable.");
	}

	ModelContent content;
	GeometryBatch batch{*m_renderer, {}};
	const auto white = m_renderAssets ? m_renderAssets->White() : rendering::TextureHandle{};

	const auto save = [&]
	{
		content.revision = m_nextModelRevision;
		content.registeredGeometries = batch.handles;
		auto result = m_models.Register(std::move(content));

		if (result.result.IsSuccess())
		{
			batch.committed = true;
			++m_nextModelRevision;
		}

		return result;
	};

	if (const auto* builtin = FindBuiltinMeshAsset(guid))
	{
		GeometryInfo placement;
		placement.texture = white;

		if (builtin->mesh == DefaultMesh::Quad && m_renderAssets)
		{
			placement.geometry = m_renderAssets->Quad();
		}
		else
		{
			const auto model = GetDefaultModel(builtin->mesh);

			if (model.empty())
			{
				return Fail("Failed to generate built-in mesh.");
			}

			const auto& mesh = model.front();
			std::vector<rendering::MeshVertex> vertices;
			vertices.reserve(mesh.vertices.size());

			for (const auto& source : mesh.vertices)
			{
				rendering::MeshVertex vertex{};
				vertex.position = source.position;
				vertex.normal = source.normal;
				vertex.tangent = source.tangent;
				vertex.uv.x = source.uv.x;
				vertex.uv.y = source.uv.y;
				vertex.color = source.color;
				vertices.push_back(vertex);
			}

			rendering::GeometryDesc desc;
			desc.vertices = vertices;
			desc.indices = mesh.indices;
			batch.handles.reserve(1);
			auto geometry = batch.Register(desc);

			if (!geometry.result.IsSuccess())
			{
				return {std::move(geometry.result), std::nullopt};
			}

			placement.geometry = geometry.handle;
		}

		content.placements.push_back(placement);
		return save();
	}

	const auto* entry = GetAssetEntry(guid);
	const auto root = fs::absolute(m_assetRoot).lexically_normal();
	rendering::assets::ModelData imported;
	auto parsed = rendering::assets::LoadModel(root, fs::u8path(entry->relativePath), imported);
	
	if (!parsed.IsSuccess())
	{
		return {std::move(parsed), std::nullopt};
	}

	using TextureReference = std::variant<std::monostate, Guid, std::string>;
	std::vector<TextureReference> references;
	references.reserve(imported.meshes.size());

	for (const auto& mesh : imported.meshes)
	{
		if (mesh.texturePath.empty())
		{
			references.emplace_back();
			continue;
		}

		const auto path = (root / mesh.texturePath).lexically_normal();
		const auto* texture = GetAssetEntryByPath(PathKey(path.lexically_relative(root)));

		if (texture && texture->type == AssetType::Texture)
		{
			references.emplace_back(texture->guid);
			Include(content.textureAssetDependencies, texture->guid);
		}
		else
		{
			auto key = PathKey(path);
			Include(content.textureDependencies, key);
			references.emplace_back(std::move(key));
		}
	}

	m_assetPathDependencies.insert_or_assign(guid, content.textureDependencies);
	auto loaded = LoadDependencies(guid, content.textureAssetDependencies);

	if (!loaded.IsSuccess())
	{
		return {std::move(loaded), std::nullopt};
	}

	if (imported.placements.empty())
	{
		return Fail("Model has no mesh placements: " + entry->relativePath);
	}

	std::vector<GeometryInfo> meshes(imported.meshes.size());
	batch.handles.reserve(imported.meshes.size());
	content.meshSkins.reserve(imported.meshes.size());

	for (std::size_t i = 0; i < imported.meshes.size(); ++i)
	{
		auto& source = imported.meshes[i];
		auto& mesh = meshes[i];
		mesh.texture = white;
		const auto& reference = references[i];
		std::optional<TextureAssetHandle> handle;

		if (const auto* id = std::get_if<Guid>(&reference))
		{
			handle = FindLoadedAsset<TextureAssetHandle>(*id);
		}
		else if (const auto* key = std::get_if<std::string>(&reference))
		{
			auto texture = LoadUncataloguedTexture(*key);

			if (!texture.result.IsSuccess())
			{
				return texture;
			}

			handle = std::get<TextureAssetHandle>(*texture.handle);
		}

		if (!std::holds_alternative<std::monostate>(reference))
		{
			const auto* texture = handle ? m_textures.Find(*handle) : nullptr;

			if (!texture)
			{
				return Fail("Model texture is unavailable: " + entry->relativePath);
			}

			mesh.texture = texture->texture;
		}

		if (source.valid)
		{
			rendering::VertexStreamDesc skinStream;
			auto geometry = batch.Register(source.Description(skinStream));

			if (!geometry.result.IsSuccess())
			{
				return {std::move(geometry.result), std::nullopt};
			}

			mesh.geometry = geometry.handle;
		}

		content.meshSkins.push_back(std::move(source.skin));
	}

	content.placements.reserve(imported.placements.size());

	for (const auto& source : imported.placements)
	{
		GeometryInfo placement;

		if (source.meshIndex < meshes.size())
		{
			placement = meshes[source.meshIndex];
			placement.meshIndex = source.meshIndex;
		}

		placement.localToModel = source.localToModel;
		content.placements.push_back(placement);
	}

	content.nodes = std::move(imported.nodes);
	content.animation.reserve(imported.animationClips.size());

	for (auto& clip : imported.animationClips)
	{
		ModelAnimationMetadata metadata;
		metadata.name = std::move(clip.name);
		metadata.duration = clip.durationTicks;
		metadata.ticksPerSecond = clip.ticksPerSecond;
		metadata.channels.reserve(clip.channels.size());

		content.animation.push_back(std::move(metadata));
	}

	return save();
}

template<class Description>
AssetLoadResult AssetManager::RegisterRuntimeMaterial(const Description& desc)
{
	if (!m_renderer)
	{
		return Fail("Renderer is unavailable.");
	}

	auto material = m_renderer->RegisterMaterial(desc);

	if (!material.result.IsSuccess())
	{
		return {std::move(material.result), std::nullopt};
	}

	MaterialContent content;
	content.handle = material.handle;
	content.runtimeCreated = true;
	
	return RegisterOwned(
		[&] { return m_materials.Register(std::move(content)); },
		[&] { (void)m_renderer->DestroyMaterial(material.handle); });
}

AssetLoadResult AssetManager::RegisterMaterialAsset(const rendering::MaterialDesc& desc)
{
	return RegisterRuntimeMaterial(desc);
}

AssetLoadResult AssetManager::RegisterMaterialAsset(const rendering::ShaderMaterialDesc& desc)
{
	return RegisterRuntimeMaterial(desc);
}

AssetLoadResult AssetManager::LoadMaterialAsset(const Guid& guid)
{
	const auto* entry = GetAssetEntry(guid);

	MaterialAsset source;
	auto parsed = ::LoadMaterialAsset(fs::path(m_assetRoot) / fs::u8path(entry->relativePath), source);
	
	if (!parsed.IsSuccess())
	{
		return {std::move(parsed), std::nullopt};
	}

	MaterialContent content;
	content.shader = source.shader;
	std::vector<Guid> dependencies{source.shader};

	for (const auto& parameter : source.parameters)
	{
		if (const auto* texture = std::get_if<Guid>(&parameter.defaultValue))
		{
			Include(content.textures, *texture);
			Include(dependencies, *texture);
		}
	}

	m_assetDependencies.insert_or_assign(guid, dependencies);
	const auto* shaderEntry = GetAssetEntry(source.shader);

	if (!shaderEntry || shaderEntry->type != AssetType::MaterialShader)
	{
		return Fail("Expected a material shader: " + source.shader.ToString());
	}

	for (const auto& texture : content.textures)
	{
		const auto* textureEntry = GetAssetEntry(texture);

		if (!textureEntry || textureEntry->type != AssetType::Texture)
		{
			return Fail("Expected a texture: " + texture.ToString());
		}
	}

	auto loaded = LoadDependencies(guid, std::move(dependencies));
	
	if (!loaded.IsSuccess())
	{
		return {std::move(loaded), std::nullopt};
	}

	const auto shaderHandle = FindLoadedAsset<MaterialShaderAssetHandle>(source.shader);
	const auto* shader = shaderHandle ? m_materialShaders.Find(*shaderHandle) : nullptr;
	
	if (!shader || !m_renderer)
	{
		return Fail("Material shader or Renderer is unavailable.");
	}

	rendering::ShaderMaterialDesc desc;
	desc.shader = shader->handle;
	desc.renderSettings = source.renderSettings;
	desc.parameters.reserve(source.parameters.size());

	for (const auto& parameter : source.parameters)
	{
		rendering::MaterialParameter value;
		value.name = parameter.name;

		if (const auto* id = std::get_if<Guid>(&parameter.defaultValue))
		{
			const auto handle = FindLoadedAsset<TextureAssetHandle>(*id);
			const auto* texture = handle ? m_textures.Find(*handle) : nullptr;

			if (!texture)
			{
				return Fail("Material texture is unavailable: " + id->ToString());
			}

			value.value = texture->texture;
		}
		else
		{
			std::visit([&](const auto& item)
			{
				if constexpr (!std::is_same_v<std::decay_t<decltype(item)>, Guid>)
				{
					value.value = item;
				}
			}, parameter.defaultValue);
		}

		desc.parameters.push_back(std::move(value));
	}

	auto material = m_renderer->RegisterMaterial(desc);

	if (!material.result.IsSuccess())
	{
		return {std::move(material.result), std::nullopt};
	}

	content.handle = material.handle;
	return RegisterOwned(
		[&] { return m_materials.Register(std::move(content)); },
		[&] { (void)m_renderer->DestroyMaterial(material.handle); });
}

AssetLoadResult AssetManager::LoadMaterialShaderAsset(const Guid& guid)
{
	if (!m_renderer ||
		!m_renderAssets ||
		m_renderAssets->MeshShaders().materialIncludes.empty())
	{
		return Fail("Renderer or material shader includes are unavailable.");
	}

	const auto* entry = GetAssetEntry(guid);
	rendering::MaterialShaderDesc desc;

	auto loaded = LoadProjectMaterialShader(
		fs::absolute(m_assetRoot),
		fs::u8path(entry->relativePath),
		guid,
		m_renderAssets->MeshShaders().
		materialIncludes,
		desc);

	if (!loaded.IsSuccess())
	{
		return {std::move(loaded), std::nullopt};
	}

	auto shader = m_renderer->RegisterMaterialShader(desc);

	if (!shader.result.IsSuccess())
	{
		return {std::move(shader.result), std::nullopt};
	}

	return m_materialShaders.Register(MaterialShaderContent{shader.handle});
}

AssetLoadResult AssetManager::LoadAudioAsset(const Guid& guid)
{
	if (!m_pAudioManager)
	{
		return Fail("AudioManager is unavailable.");
	}

	const auto path = GetAssetPath(guid);
	const auto audio = m_pAudioManager->Load(path);

	if (audio == InvalidAudioHandle)
	{
		return Fail("Failed to load audio asset: " + path);
	}

	return RegisterOwned(
		[&] { return m_audio.Register(AudioContent{audio}); },
		[&] { (void)m_pAudioManager->Unload(audio); });
}

bool AssetManager::HasLoadedDependent(const Guid& guid) const
{
	for (const auto& [parent, handle] : m_loadedAssets)
	{
		if (parent == guid)
		{
			continue;
		}

		const auto dependencies = m_assetDependencies.find(parent);

		if (dependencies != m_assetDependencies.end() &&
			std::ranges::find(dependencies->second, guid) != dependencies->second.end())
		{
			return true;
		}
	}

	return false;
}

bool AssetManager::HasLoadedPathDependent(const std::string& pathKey) const
{
	for (const auto& [parent, handle] : m_loadedAssets)
	{
		const auto dependencies = m_assetPathDependencies.find(parent);

		if (dependencies != m_assetPathDependencies.end() &&
			std::ranges::find(dependencies->second, pathKey) != dependencies->second.end())
		{
			return true;
		}
	}

	return false;
}

rendering::Result AssetManager::UnloadAsset(const Guid& guid)
{
	if (!m_loadedAssets.contains(guid))
	{
		return UnloadFailure("Asset is not loaded: " + guid.ToString());
	}

	if (HasLoadedDependent(guid))
	{
		return UnloadFailure("Asset is still referenced by a loaded asset: " + guid.ToString());
	}

	return UnloadLoadedAsset(guid);
}

rendering::Result AssetManager::UnloadLoadedAsset(const Guid& guid)
{
	const auto loaded = m_loadedAssets.find(guid);

	if (loaded == m_loadedAssets.end())
	{
		return UnloadFailure("Asset is not loaded: " + guid.ToString());
	}

	// Use std::visit to determine the type of the loaded asset
	// and call the appropriate unload function.
	auto result = std::visit(
		[this, &guid](auto handle) -> rendering::Result
		{
			using Handle = decltype(handle);

			if constexpr (std::is_same_v<Handle, ModelAssetHandle>)
			{
				return UnloadModelAsset(guid);
			}
			else if constexpr (std::is_same_v<Handle, TextureAssetHandle>)
			{
				return UnloadTextureAsset(guid);
			}
			else if constexpr (std::is_same_v<Handle, MaterialAssetHandle>)
			{
				return UnloadMaterialAsset(guid);
			}
			else if constexpr (std::is_same_v<Handle, MaterialShaderAssetHandle>)
			{
				return UnloadMaterialShaderAsset(guid);
			}
			else if constexpr (std::is_same_v<Handle, AudioAssetHandle>)
			{
				return UnloadAudioAsset(guid);
			}
			else
			{
				static_assert(std::is_same_v<Handle, AnimationClipAssetHandle>);
				return UnloadAnimationClipAsset(guid);
			}
		},
		loaded->second);

	if (!result.IsSuccess())
	{
		return result;
	}

	// Reference checks below must no longer count this parent.
	m_loadedAssets.erase(loaded);
	m_explicitAssets.erase(guid);

	// Reset the dependency tracking for this asset.
	rendering::Result cleanupResult;

	const auto recordFailure = [&](rendering::Result failure)
		{
			if (!failure.IsSuccess() && cleanupResult.IsSuccess())
			{
				cleanupResult = std::move(failure);
			}
		};

	// Unload dependent assets that are no longer referenced by any loaded asset.
	if (const auto dependencies = m_assetDependencies.find(guid);
		dependencies != m_assetDependencies.end())
	{
		for (const Guid& dependency : dependencies->second)
		{
			if (m_loadedAssets.contains(dependency) &&
				!m_explicitAssets.contains(dependency) &&
				!HasLoadedDependent(dependency))
			{
				recordFailure(UnloadLoadedAsset(dependency));
			}
		}
	}

	// Unload uncatalogued textures that are no longer referenced by any loaded asset.
	if (const auto dependencies = m_assetPathDependencies.find(guid);
		dependencies != m_assetPathDependencies.end())
	{
		for (const auto& pathKey : dependencies->second)
		{
			if (!HasLoadedPathDependent(pathKey))
			{
				recordFailure(UnloadUncataloguedTexture(pathKey));
			}
		}
	}

	if (!cleanupResult.IsSuccess())
	{
		cleanupResult.message =
			"Asset unloaded, dependency cleanup failed for " + guid.ToString() +
			": " + cleanupResult.message;
	}

	return cleanupResult;
}

rendering::Result AssetManager::UnloadModelAsset(const Guid& guid)
{
	const auto handle = FindLoadedAsset<ModelAssetHandle>(guid);
	auto* model = handle ? m_models.FindMutable(*handle) : nullptr;

	if (!model)
	{
		return UnloadFailure("Model asset is not registered.");
	}

	// Only geometries owned by this model are listed here. The built-in Quad
	// borrowed from RenderAssetResources is excluded.
	while (!model->registeredGeometries.empty())
	{
		if (!m_renderer)
		{
			return UnloadFailure("Renderer is unavailable.");
		}

		const auto geometry = model->registeredGeometries.back();
		auto result = m_renderer->DestroyGeometry(geometry);

		if (!result.IsSuccess())
		{
			return result;
		}

		model->registeredGeometries.pop_back();

		for (auto& placement : model->placements)
		{
			if (placement.geometry == geometry)
			{
				placement.geometry = {};
			}
		}
	}

	return m_models.Destroy(*handle);
}

rendering::Result AssetManager::DestroyTextureAsset(TextureAssetHandle handle)
{
	if (!m_renderer)
	{
		return UnloadFailure("Renderer is unavailable.");
	}

	return ReleaseRegisteredAsset(
		m_textures, handle, [this](const TextureContent& content)
		{
			return m_renderer->DestroyTexture(content.texture);
		});
}

rendering::Result AssetManager::UnloadTextureAsset(const Guid& guid)
{
	const auto handle = FindLoadedAsset<TextureAssetHandle>(guid);

	if (!handle)
	{
		return UnloadFailure("Texture asset is not registered.");
	}

	return DestroyTextureAsset(*handle);
}

rendering::Result AssetManager::UnloadUncataloguedTexture(const std::string& pathKey)
{
	const auto found = m_dependencyTextures.find(pathKey);

	if (found == m_dependencyTextures.end())
	{
		return {};
	}

	if (m_textures.Find(found->second))
	{
		auto result = DestroyTextureAsset(found->second);

		if (!result.IsSuccess())
		{
			return result;
		}
	}

	m_dependencyTextures.erase(found);
	return {};
}

rendering::Result AssetManager::DestroyMaterialAsset(MaterialAssetHandle handle)
{
	const auto* material = m_materials.Find(handle);

	if (!m_renderer || !material || !material->runtimeCreated)
	{
		return UnloadFailure("Runtime material or Renderer is unavailable.");
	}

	return ReleaseRegisteredAsset(m_materials, handle, [this](const MaterialContent& content)
	{
		return m_renderer->DestroyMaterial(content.handle);
	});
}

rendering::Result AssetManager::UnloadMaterialAsset(const Guid& guid)
{
	const auto handle = FindLoadedAsset<MaterialAssetHandle>(guid);

	if (!handle || !m_renderer)
	{
		return UnloadFailure("Material asset or Renderer is unavailable.");
	}

	return ReleaseRegisteredAsset(
		m_materials,
		*handle,
		[this](const MaterialContent& content)
		{
			return m_renderer->DestroyMaterial(content.handle);
		});
}

rendering::Result AssetManager::UnloadMaterialShaderAsset(const Guid& guid)
{
	const auto handle = FindLoadedAsset<MaterialShaderAssetHandle>(guid);

	if (!handle || !m_renderer)
	{
		return UnloadFailure("Material shader asset or Renderer is unavailable.");
	}

	return ReleaseRegisteredAsset(
		m_materialShaders,
		*handle,
		[this](const MaterialShaderContent& content)
		{
			return m_renderer->DestroyMaterialShader(content.handle);
		});
}

rendering::Result AssetManager::UnloadAudioAsset(const Guid& guid)
{
	const auto handle = FindLoadedAsset<AudioAssetHandle>(guid);

	if (!handle || !m_pAudioManager)
	{
		return UnloadFailure("Audio asset or AudioManager is unavailable.");
	}

	return ReleaseRegisteredAsset(
		m_audio,
		*handle,
		[this](const AudioContent& content) -> rendering::Result
		{
			if (m_pAudioManager->IsLoaded(content.audio) &&
				!m_pAudioManager->Unload(content.audio))
			{
				return UnloadFailure("AudioManager rejected the unload request.");
			}

			return {};
		});
}

rendering::Result AssetManager::UnloadAnimationClipAsset(const Guid& guid)
{
	const auto handle = FindLoadedAsset<AnimationClipAssetHandle>(guid);

	if (!handle)
	{
		return UnloadFailure("Animation clip asset is not registered.");
	}

	return m_animationClips.Destroy(*handle);
}

rendering::Result AssetManager::ReplaceLoadedAsset(std::span<const Guid> desiredAssets)
{
	//---------------------------------------------------------------------------------
	// Load all desired assets first.
	//---------------------------------------------------------------------------------
	std::unordered_set<Guid> desired;
	desired.reserve(desiredAssets.size());

	for (const auto& guid : desiredAssets)
	{
		if (!desired.insert(guid).second)
		{
			continue; // Skip duplicates
		}

		// Load new asset or reuse existing one.
		auto loaded = EnsureAssetLoaded(guid);

		if (!loaded.result.IsSuccess())
		{
			loaded.result.message =
				"Could not load desired asset " + guid.ToString() +
				": " + loaded.result.message;
			return std::move(loaded.result);
		}
	}

	// All desired assets are now loaded and available.

	//---------------------------------------------------------------------------------
	// Unload all loaded assets that are not desired.
	//---------------------------------------------------------------------------------
	m_explicitAssets.swap(desired);

	// Lambda to record the first failure encountered during cleanup.
	rendering::Result cleanupResult;
	const auto recordFailure = [&](rendering::Result failure)
		{
			if (!failure.IsSuccess() && cleanupResult.IsSuccess())
			{
				cleanupResult = std::move(failure);
			}
		};

	// Store the assets that have already been attempted to unload to avoid infinite loops.
	std::unordered_set<Guid> attempted;

	while (true)
	{
		std::optional<Guid> candidate;

		for (const auto& [guid, handle] : m_loadedAssets)
		{
			// Not desired, not already attempted,
			// and not referenced by any other loaded asset.
			if (!m_explicitAssets.contains(guid) &&
				!attempted.contains(guid) &&
				!HasLoadedDependent(guid))
			{
				candidate = guid;
				break;
			}
		}

		if (!candidate)
		{
			break;
		}

		attempted.insert(*candidate);

		// Attempt to unload the candidate asset.
		recordFailure(UnloadLoadedAsset(*candidate));
	}

	//---------------------------------------------------------------------------------
	// Unload uncatalogued textures that are no longer referenced by any loaded asset.
	//---------------------------------------------------------------------------------
	for (auto it = m_dependencyTextures.begin(); it != m_dependencyTextures.end();)
	{
		if (HasLoadedPathDependent(it->first))
		{
			++it;
			continue;
		}

		const std::string pathKey = it->first;
		++it;

		recordFailure(UnloadUncataloguedTexture(pathKey));
	}

	if (!cleanupResult.IsSuccess())
	{
		cleanupResult.message =
			"Desired assets are loaded, but asset cleanup failed: " +
			cleanupResult.message;
	}

	return cleanupResult;
}
