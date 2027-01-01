#pragma once

#include "Engine/Core/GUID/Guid.h"
#include "Engine/Resource/AssetType.h"
#include "Engine/Resource/AssetChange.h"
#include "RendererAssets/AssetFiles.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Resource/AssetHandle.h"
#include "Engine/Resource/AssetContent.h"
#include "Engine/Resource/AnimationClip.h"

#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <string>
#include <vector>
#include <filesystem>
#include <deque>
#include <utility>
#include <unordered_set>
#include <list>

class RenderAssetResources;
class SceneBase;
namespace rendering { class Renderer; }
class AudioManager;

//------------------------------------------------------------------------------------
// AssetManager class
// Scans and stores all asset information in the project directory.
// Scan all asset files and create .meta file if it doesn't exist.
// Load meta file and store the asset information in catalog(not loaded at that time).
// Provide functions to load asset when it gets requested.
//------------------------------------------------------------------------------------

// Information about an asset file.
struct AssetEntry
{
	Guid guid;								// Unique identifier for the asset
	std::string relativePath;				// Relative path to the asset file
	AssetType type = AssetType::Unknown;	// Type of the asset
};


// Unified expression of an loaded asset identity and its dependencies.
struct LoadedAssetRecord
{
	AssetHandle handle;
	std::vector<Guid> dependencies;	// List of asset GUIDs that this asset depends on.
};

// Returns the handle with the result.
struct AssetLoadResult
{
	rendering::Result result;
	std::optional<AssetHandle> handle;

	template<class Handle>
	std::optional<Handle> GetHandle() const
	{
		if (result.IsSuccess() && handle)
		{
			if (const auto* typed = std::get_if<Handle>(&*handle))
			{
				return *typed;
			}
		}

		return std::nullopt;
	}
};

// Unified expression of an asset registry.
template<class Handle, class Content>
class AssetRegistry
{
public:
	AssetLoadResult Register(Content content)
	{
		for (std::uint32_t index = 0; index < m_slots.size(); ++index)
		{
			auto& slot = m_slots[index];

			if (!slot.content && slot.generation != Handle::InvalidIndex)
			{
				slot.content.emplace(std::move(content));
				return {{}, AssetHandle{Handle{index, slot.generation}}};
			}
		}

		if (m_slots.size() >= Handle::InvalidIndex)
		{
			return {Failure("Asset registry is full."), std::nullopt};
		}

		const auto index = static_cast<std::uint32_t>(m_slots.size());
		m_slots.push_back({std::move(content), 0});

		return {{}, AssetHandle{Handle{index, 0}}};
	}

	const Content* Find(Handle handle) const
	{
		if (handle.slotIndex >= m_slots.size())
		{
			return nullptr;
		}

		const auto& slot = m_slots[handle.slotIndex];

		return
			slot.content &&
			slot.generation == handle.generation ?
			&*slot.content : nullptr;
	}

	Content* FindMutable(Handle handle)
	{
		return const_cast<Content*>(std::as_const(*this).Find(handle));
	}

	rendering::Result Destroy(Handle handle)
	{
		if (!Find(handle))
		{
			return Failure("Invalid asset handle.");
		}

		auto& slot = m_slots[handle.slotIndex];
		slot.content.reset();
		++slot.generation;

		return {};
	}

private:
	static rendering::Result Failure(const char* message)
	{
		rendering::Result result;
		result.succeeded = false;
		result.message = message;
		return result;
	}

	struct Slot
	{
		std::optional<Content> content;
		std::uint32_t generation;
	};

	std::deque<Slot> m_slots;
};

enum class AssetCatalogErrorCode { None, IoError, InvalidMetadata, DuplicateGuid, InvalidPath };

struct AssetCatalogError
{
	AssetCatalogErrorCode code = AssetCatalogErrorCode::None;
	std::string path;
	std::string message;
};

class AssetManager
{
	// Allow the transition test to simulate a stale registry slot during teardown.
	friend struct SceneManagerAssetTestAccess;

public:
	AssetManager() = default;
	~AssetManager();

	// Initialize the AssetManager with the project directory
	bool Initialize(
		const std::string& projectDir,
		rendering::Renderer* renderer,
		RenderAssetResources* renderAssets,
		AssetCatalogError* outError = nullptr
	);

	bool Initialize(
		const std::string& projectDir,
		rendering::Renderer* renderer,
		RenderAssetResources* renderAssets,
		AudioManager* pAudioManager,
		AssetCatalogError* outError = nullptr
	);

	// Load and unload assets by GUID.
	AssetLoadResult LoadAsset(const Guid& guid);
	rendering::Result UnloadAsset(const Guid& guid);

	// Replace the currently loaded assets with the desired assets.
	// Keep the assets that are loaded and desired, and unload the assets that are loaded but not desired.
	rendering::Result ReplaceLoadedAsset(std::span<const Guid> desiredAssets);

	// Variant handle type finder.
	std::optional<AssetHandle> FindLoadedAsset(const Guid& assetId);

	// Concrete handle type finder.
	template<class Handle>
	std::optional<Handle> FindLoadedAsset(const Guid& assetId)
	{
		const auto asset = FindLoadedAsset(assetId);

		if (!asset)
		{
			return std::nullopt;
		}

		if (const auto* handle = std::get_if<Handle>(&*asset))
		{
			return *handle;
		}

		return std::nullopt;
	}

	bool IsLoaded(const Guid& assetId);

	// Overloads of finder for a loaded asset content by concrete handle type.
	const ModelContent* FindAssetContent(ModelAssetHandle handle) const;
	const TextureContent* FindAssetContent(TextureAssetHandle handle) const;
	const MaterialContent* FindAssetContent(MaterialAssetHandle handle) const;
	const MaterialShaderContent* FindAssetContent(MaterialShaderAssetHandle handle) const;
	const AudioContent* FindAssetContent(AudioAssetHandle handle) const;
	const AnimationContent* FindAssetContent(AnimationClipAssetHandle handle) const;

	// Direct registration of an asset content without loading from disk.
	AssetLoadResult RegisterTextureAsset(const rendering::TextureDesc& desc);
	AssetLoadResult RegisterMaterialAsset(const rendering::MaterialDesc& desc);
	AssetLoadResult RegisterMaterialAsset(const rendering::ShaderMaterialDesc& desc);

	// Releases a material created by RegisterMaterialAsset. File assets use UnloadAsset.
	rendering::Result DestroyMaterialAsset(MaterialAssetHandle handle);

	// Transactional catalog refresh. Failure preserves catalog and pending events.
	bool Refresh(AssetCatalogError* outError = nullptr);

	bool NotifyAssetChanged(const std::string& relativePath, AssetCatalogError* outError = nullptr);

	// Queues a content-only change for an identity already validated by this
	// catalog. Editor atomic saves use this after the filesystem commit; no
	// whole-catalog rescan can make that commit appear to fail afterward.
	bool NotifyAssetContentReplaced(const Guid& guid);
	std::vector<AssetChange> TakePendingChanges();

	static AssetType DetermineAssetType(const std::string& extension);

	// Look up funcctions.
	const AssetEntry* GetAssetEntryByPath(const std::string& relativePath) const;
	const AssetEntry* GetAssetEntry(const Guid& guid) const;
	std::vector<AssetEntry> GetAssetEntries(AssetType type) const;
	std::string GetAssetPath(const Guid& guid) const;
	const std::string& GetAssetRoot() const { return m_assetRoot; }

private:
	std::unordered_map<Guid, AssetEntry> m_catalog;						// GUID -> Entry (Subscribe without loading)
	std::unordered_map<std::string, Guid> m_pathToId;					// Path -> GUID (Reverse lookup)
	std::unordered_map<Guid, AssetHandle> m_loadedAssets;				// GUID -> Handle (Loaded assets)
	std::unordered_map<Guid, std::vector<Guid>> m_assetDependencies;	// GUID -> Dependencies (Loaded assets)

	std::string m_assetRoot;	// Root directory for assets

	//---------------------------------------------------------------------
	// Loaded asset registries.
	//---------------------------------------------------------------------
	AssetRegistry<ModelAssetHandle, ModelContent> m_models;
	AssetRegistry<TextureAssetHandle, TextureContent> m_textures;
	AssetRegistry<MaterialAssetHandle, MaterialContent> m_materials;
	AssetRegistry<MaterialShaderAssetHandle, MaterialShaderContent> m_materialShaders;
	AssetRegistry<AudioAssetHandle, AudioContent> m_audio;
	AssetRegistry<AnimationClipAssetHandle, AnimationContent> m_animationClips;

	//---------------------------------------------------------------------
	// File state tracking for change detection.
	//---------------------------------------------------------------------
	struct FileState
	{
		std::filesystem::file_time_type writeTime;
		std::uintmax_t size;
		std::filesystem::file_time_type metaWriteTime;
		std::uintmax_t metaSize;
		friend bool operator==(const FileState&, const FileState&) = default;
	};

	std::unordered_map<Guid, FileState> m_fileStates;
	std::vector<AssetChange> m_pendingChanges;

	//---------------------------------------------------------------------
	// Asset loading state tracking.
	//---------------------------------------------------------------------
	std::unordered_set<Guid> m_explicitAssets;	// Track assets explicitly requested to remain loaded during ReplaceLoadedAsset.
	std::unordered_set<Guid> m_loadingAssets;	// Track assets currently being loaded to prevent recursive loading.

	//---------------------------------------------------------------------
	// Asset dependency tracking for uncatalogued textures.
	//---------------------------------------------------------------------
	std::unordered_map<std::string, TextureAssetHandle> m_dependencyTextures;
	std::unordered_map<Guid, std::vector<std::string>> m_assetPathDependencies;
	std::uint64_t m_nextModelRevision = 1;

	//---------------------------------------------------------------------
	// References to necessary engine systems for asset loading
	//---------------------------------------------------------------------
	rendering::Renderer* m_renderer = nullptr;
	RenderAssetResources* m_renderAssets = nullptr;
	AudioManager* m_pAudioManager = nullptr;

private:

	// Return the loaded asset handle.
	// If the asset is not loaded, load it and return the handle.
	AssetLoadResult EnsureAssetLoaded(const Guid& guid);

	// Ensure that all dependencies of the asset are loaded.
	// Used in the every loading helper for each asset types if required.
	rendering::Result LoadDependencies(const Guid& parent, std::vector<Guid> dependencies);

	// Helper functions to load specific asset types.
	AssetLoadResult LoadModelAsset(const Guid& guid);
	AssetLoadResult LoadTextureAsset(const Guid& guid);
	AssetLoadResult LoadMaterialAsset(const Guid& guid);
	template<class Description>
	AssetLoadResult RegisterRuntimeMaterial(const Description& desc);
	AssetLoadResult LoadMaterialShaderAsset(const Guid& guid);
	AssetLoadResult LoadAudioAsset(const Guid& guid);
	AssetLoadResult LoadAnimationClipAsset(const Guid& guid);

	// Helper functions to unload specific asset types.
	rendering::Result UnloadLoadedAsset(const Guid& guid);
	rendering::Result UnloadModelAsset(const Guid& guid);
	rendering::Result UnloadTextureAsset(const Guid& guid);
	rendering::Result UnloadMaterialAsset(const Guid& guid);
	rendering::Result UnloadMaterialShaderAsset(const Guid& guid);
	rendering::Result UnloadAudioAsset(const Guid& guid);
	rendering::Result UnloadAnimationClipAsset(const Guid& guid);

	// Helper functions to check if an asset has any loaded dependents.
	bool HasLoadedDependent(const Guid& guid) const;
	bool HasLoadedPathDependent(const std::string& pathKey) const;

	// Helper for managing texture assets.
	// Model asset references to textures that are not stored in the catalog.
	AssetLoadResult RegisterTextureAsset(const std::filesystem::path& file);
	AssetLoadResult LoadUncataloguedTexture(const std::string& pathKey);
	rendering::Result DestroyTextureAsset(TextureAssetHandle handle);
	rendering::Result UnloadUncataloguedTexture(const std::string& pathKey);

	// Scans root directory recursively and creates or resolves a GUID for each asset file via .meta sidecar file.
	// No asset is loaded at this time, only the catalog is built.
	bool ScanAssetDirectory(const std::string& rootDir, const std::string& notifiedPath, AssetCatalogError* outError);

	// Helper function to identify shader asset type
	// based on file extension and optional type string.
	static AssetType IdentifyShaderAsset(
		const std::string& extension,
		const std::string& typeStr);
};
