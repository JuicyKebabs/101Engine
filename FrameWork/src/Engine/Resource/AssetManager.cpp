#include "AssetManager.h"
#include "Engine/Core/GUID/GuidGenerator.h"
#include "Engine/Resource/MetaFile.h"
#include "Engine/Resource/RenderAssetResources.h"
#include "Engine/Resource/BuiltinMeshAssets.h"
#include "Engine/Audio/AudioManager.h"
#include "Engine/Core/Debug/Debug.h"

#include <filesystem>
#include <algorithm>

namespace fs = std::filesystem;

namespace
{

bool FailCatalog(
	AssetCatalogError* error,
	AssetCatalogErrorCode code,
	std::string path,
	std::string message)
{
	DBG("AssetManager: %s: %s", path.c_str(), message.c_str());

	if (error)
	{
		*error = {code, std::move(path), std::move(message)};
	}

	return false;
}

}

bool AssetManager::Initialize(
	const std::string& projectDir,
	rendering::Renderer* renderer,
	RenderAssetResources* renderAssets,
	AssetCatalogError* outError)
{
	return Initialize(
		projectDir,
		renderer,
		renderAssets,
		nullptr,
		outError);
}

bool AssetManager::Initialize(
	const std::string& projectDir,
	rendering::Renderer* renderer,
	RenderAssetResources* renderAssets,
	AudioManager* pAudioManager,
	AssetCatalogError* outError)
{
	if (!m_sceneUsage.empty())
	{
		return FailCatalog(
			outError,
			AssetCatalogErrorCode::IoError,
			projectDir,
			"Cannot reinitialize AssetManager while Scene resource ownership is live.");
	}

	// Scan the asset directory and build the catalog of assets.
	if (!ScanAssetDirectory(projectDir, "", outError))
	{
		return false;
	}

	m_renderer = renderer;
	m_renderAssets = renderAssets;
	m_pAudioManager = pAudioManager;
	m_loadedModels.clear();
	m_dependencyTextures.clear();
	m_sceneUsage.clear();
	m_loadedTextures.clear();
	m_loadedAudio.clear();
	m_loadedAnimationClips.clear();
	m_loadedMaterialShaders.clear();

	for (auto& cached : m_animationClipCache)
	{
		cached.clip.reset();
	}

	return true;
}

bool AssetManager::Refresh(AssetCatalogError* outError)
{
	return ScanAssetDirectory(m_assetRoot, "", outError);
}

bool AssetManager::NotifyAssetChanged(const std::string& relativePath, AssetCatalogError* outError)
{
	const fs::path path(relativePath);

	if (path.empty() || path.is_absolute() || path.has_root_name() ||
		std::find(path.begin(), path.end(), fs::path("..")) != path.end() ||
		path.lexically_normal() == ".")
	{
		return FailCatalog(
			outError,
			AssetCatalogErrorCode::InvalidPath,
			relativePath,
			"Expected an asset-root relative path.");
	}

	// Force Modified even when an explicit save preserves file size/timestamp.
	return ScanAssetDirectory(m_assetRoot, path.lexically_normal().generic_string(), outError);
}

bool AssetManager::NotifyAssetContentReplaced(const Guid& guid)
{
	const auto entry = m_catalog.find(guid);

	if (entry == m_catalog.end())
	{
		return false;
	}

	const AssetChange change{ AssetChangeKind::Modified, entry->second.type, guid, entry->second.relativePath };
	const auto latest =
		std::find_if(
			m_pendingChanges.rbegin(), m_pendingChanges.rend(),
			[&](const AssetChange& existing)
			{
				return existing.guid == change.guid && existing.relativePath == change.relativePath;
			});

	if (latest == m_pendingChanges.rend() || *latest != change)
	{
		m_pendingChanges.push_back(change);
	}

	return true;
}

std::vector<AssetChange> AssetManager::TakePendingChanges()
{
	std::vector<AssetChange> changes;
	changes.swap(m_pendingChanges);
	return changes;
}

bool AssetManager::ScanAssetDirectory(
	const std::string& rootDir,
	const std::string& notifiedPath,
	AssetCatalogError* outError)
{
	if (outError)
	{
		*outError = {};
	}

	try
	{
		if (rootDir.empty() || !fs::is_directory(rootDir))
		{
			return FailCatalog(
				outError,
				AssetCatalogErrorCode::IoError,
				rootDir,
				"Asset root is not an existing directory.");
		}

		std::string newRoot = fs::absolute(rootDir).lexically_normal().string();
		decltype(m_catalog) catalog;
		decltype(m_pathToId) pathToId;
		decltype(m_fileStates) fileStates;

		//-----------------------------------------------------------------------
		// Scan built-in mesh assets and add them to the catalog
		// for displaying on the asset browser.
		//-----------------------------------------------------------------------
		for (const BuiltinMeshAsset& builtin : GetBuiltinMeshAssets())
		{
			const std::string path(builtin.path);
			catalog.emplace(builtin.guid, AssetEntry{ builtin.guid, path, AssetType::Mesh });
			pathToId.emplace(path, builtin.guid);
		}

		//-----------------------------------------------------------------------
		// Scan the asset directory recursively and build the catalog of assets.
		//-----------------------------------------------------------------------
		std::vector<fs::path> files;

		for (const auto& file : fs::recursive_directory_iterator(newRoot))
		{
			const auto extension = file.path().extension().string();
			if (file.is_regular_file() &&
				(DetermineAssetType(extension) != AssetType::Unknown || _stricmp(extension.c_str(), ".hlsl") == 0))
			{
				files.push_back(file.path());
			}
		}

		std::sort(files.begin(), files.end());

		//-----------------------------------------------------------------------
		// Identify asset types and load metadata for each asset file.
		//-----------------------------------------------------------------------
		for (const auto& path : files)
		{
			const auto relativePath = path.lexically_relative(newRoot).generic_string();
			const auto sourcePath = path.string();
			const auto extension = path.extension().string();

			if (!fs::exists(path.string() + ".meta"))
			{
				continue;
			}

			// Find the corresponding meta file.
			const auto metadata = MetaFile::TryLoadMetadata(sourcePath);

			if (!metadata)
			{
				return FailCatalog(
					outError, AssetCatalogErrorCode::InvalidMetadata,
					relativePath + ".meta", "Existing metadata is invalid.");
			}

			AssetType type = DetermineAssetType(extension);

			// Identify the shader asset type based on it's file extension
			// and optional type string in the metadata.
			AssetType shaderType = IdentifyShaderAsset(extension, metadata->type.value_or(""));

			if (shaderType != AssetType::Unknown)
			{
				type = shaderType;
			}

			// Report an Unsupported asset.
			if (type == AssetType::Unknown)
			{
				return FailCatalog(
					outError, AssetCatalogErrorCode::InvalidMetadata,
					relativePath + ".meta", "Explicit asset type is unsupported for this extension.");
			}

			const auto existing = MetaFile::TryLoad(path.string());

			if (!existing)
			{
				return FailCatalog(
					outError,
					AssetCatalogErrorCode::InvalidMetadata,
					relativePath + ".meta",
					"Existing metadata is invalid; its identity was not replaced.");
			}

			const Guid id = metadata->guid;

			// Check for duplicate GUIDs in the catalog.
			const auto duplicate = catalog.find(id);

			if (duplicate != catalog.end())
			{
				return FailCatalog(
					outError,
					AssetCatalogErrorCode::DuplicateGuid,
					relativePath + ".meta",
					"GUID also belongs to " + duplicate->second.relativePath + "; catalog was not updated.");
			}

			// Store the asset entry in the catalog and path-to-ID mapping.
			catalog.emplace(id, AssetEntry{ id, relativePath, type });
			pathToId.emplace(relativePath, id);
		}

		for (const auto& [id, entry] : catalog)
		{
			if (FindBuiltinMeshAsset(id))
			{
				continue;
			}

			const fs::path path = fs::path(newRoot) / entry.relativePath;
			const fs::path meta = path.string() + ".meta";

			fileStates.emplace(
				id,
				FileState{ fs::last_write_time(path), fs::file_size(path),
					fs::last_write_time(meta), fs::file_size(meta) });
		}

		//---------------------------------------------------------------
		// Compare the new catalog with the existing catalog
		// to identify added, removed, or modified assets.
		//---------------------------------------------------------------
		std::vector<AssetChange> changes;

		// Identify removed assets.
		for (const auto& [id, old] : m_catalog)
		{
			if (FindBuiltinMeshAsset(id))
			{
				continue;
			}

			if (!catalog.contains(id))
			{
				changes.push_back({AssetChangeKind::Removed, old.type, id, old.relativePath});
			}
		}

		// Identify added or modified assets.
		for (const auto& [id, entry] : catalog)
		{
			if (FindBuiltinMeshAsset(id))
			{
				continue;
			}

			const auto old = m_catalog.find(id);

			if (old == m_catalog.end())
			{
				changes.push_back({AssetChangeKind::Added, entry.type, id, entry.relativePath});
			}
			else if (old->second.relativePath != entry.relativePath ||
					 old->second.type != entry.type ||
					 m_fileStates.at(id) != fileStates.at(id) ||
					 entry.relativePath == notifiedPath)
			{
				changes.push_back({AssetChangeKind::Modified, entry.type, id, entry.relativePath});
			}
		}

		// Sort the changes by relative path and kind.
		std::sort(
			changes.begin(),
			changes.end(),
			[](const auto& a, const auto& b)
			{
				if (a.relativePath != b.relativePath)
				{
					return a.relativePath < b.relativePath;
				}

				return a.kind < b.kind;
			});

		// Merge the new changes with any existing pending changes,
		// preserving order and avoiding duplicates.
		auto pending = m_pendingChanges;

		for (const auto& change : changes)
		{
			const auto latest = std::find_if(
				pending.rbegin(),
				pending.rend(),
				[&](const AssetChange& existing)
				{
					return existing.guid == change.guid && existing.relativePath == change.relativePath;
				});

			if (latest == pending.rend() || *latest != change)
			{
				pending.push_back(change);
			}
		}

		// Publish all catalog indices, scan observations and notifications together.
		m_assetRoot.swap(newRoot);
		m_catalog.swap(catalog);
		m_pathToId.swap(pathToId);
		m_fileStates.swap(fileStates);
		m_pendingChanges.swap(pending);
		return true;
	}
	catch (const std::exception& exception)
	{
		return FailCatalog(
			outError,
			AssetCatalogErrorCode::IoError,
			rootDir,
			exception.what());
	}
}

AssetType AssetManager::DetermineAssetType(const std::string& extension)
{
	std::string ext = extension;

	for (auto& c : ext)
	{
		c = (char)tolower((unsigned char)c);
	}

	// Mesh extensioins
	if (ext == ".fbx" || ext == ".obj" || ext == ".gltf" || ext == ".glb")
	{
		return AssetType::Mesh;
	}

	// Texture extensions
	if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".dds" || ext == ".tga")
	{
		return AssetType::Texture;
	}

	if (ext == ".wav")
	{
		return AssetType::Audio;
	}

	if (ext == ".imprint")
	{
		return AssetType::ActorImprint;
	}

	if (ext == ".scene")
	{
		return AssetType::Scene;
	}

	if (ext == ".animclip")
	{
		return AssetType::AnimationClip;
	}

	if (ext == ".material")
	{
		return AssetType::Material;
	}


	return AssetType::Unknown;
}

const AssetEntry* AssetManager::GetAssetEntryByPath(const std::string& relativePath) const
{
	auto it = m_pathToId.find(relativePath);

	if (it == m_pathToId.end())
	{
		return nullptr;
	}

	return GetAssetEntry(it->second);
}

const AssetEntry* AssetManager::GetAssetEntry(const Guid& guid) const
{
	auto it = m_catalog.find(guid);

	if (it == m_catalog.end())
	{
		return nullptr;
	}

	return &it->second;
}

std::string AssetManager::GetAssetPath(const Guid& guid) const
{
	if (FindBuiltinMeshAsset(guid))
	{
		return {};
	}

	const AssetEntry* entry = GetAssetEntry(guid);

	if (!entry)
	{
		return std::string{};
	}

	return (fs::path(m_assetRoot) / entry->relativePath).string();
}

std::vector<AssetEntry> AssetManager::GetAssetEntries(AssetType type) const
{
	std::vector<AssetEntry> entries;
	
	entries.reserve(m_catalog.size()); // Reserve space to avoid multiple allocations

	// Collect entries of the specified type
	for (const auto& [guid, entry] : m_catalog)
	{
		if (entry.type == type)
		{
			entries.push_back(entry);
		}
	}

	// Sort the entries by their relative paths for consistent ordering
	std::sort(
		entries.begin(),
		entries.end(),
		[](const AssetEntry& a, const AssetEntry& b) {
			return a.relativePath < b.relativePath;
		}
	);

	return entries;
}	

AudioHandle AssetManager::GetAudioHandle(const Guid& guid)
{
	const AssetEntry* entry = GetAssetEntry(guid);

	if (!entry || entry->type != AssetType::Audio || !m_pAudioManager)
	{
		DBG("AssetManager: GetAudioHandle - unknown, non-audio, or unavailable runtime audio asset.");
		return InvalidAudioHandle;
	}

	auto cached = m_loadedAudio.find(guid);

	if (cached != m_loadedAudio.end())
	{
		if (m_pAudioManager && m_pAudioManager->IsLoaded(cached->second))
		{
			return cached->second;
		}

		m_loadedAudio.erase(cached);
	}

	const AudioHandle handle = m_pAudioManager->Load(GetAssetPath(guid));

	if (handle != InvalidAudioHandle)
	{
		m_loadedAudio.emplace(guid, handle);
	}

	return handle;
}

AudioHandle AssetManager::GetAudioHandleByPath(const std::string& relativePath)
{
	const AssetEntry* entry = GetAssetEntryByPath(fs::path(relativePath).lexically_normal().generic_string());
	return entry ? GetAudioHandle(entry->guid) : InvalidAudioHandle;
}

rendering::MaterialShaderHandle AssetManager::GetMaterialShaderHandle(const Guid& guid)
{
	const AssetEntry* entry = GetAssetEntry(guid);

	if (!entry || entry->type != AssetType::MaterialShader)
	{
		DBG("AssetManager: Invalid material shader GUID.");
		return {};
	}

	if (!m_renderer ||
		!m_renderAssets ||
		m_renderAssets->MeshShaders().materialIncludes.empty())
	{
		DBG("AssetManager: Renderer or MeshShaders unavailable.");
		return {};
	}

	const auto registration = AcquireMaterialShader(*entry);

	if (!registration.result.IsSuccess())
	{
		DBG("MaterialShader acquisition: %s",
			registration.result.message.c_str());

		return {};
	}

	return registration.handle;
}

AssetType AssetManager::IdentifyShaderAsset(
	const std::string& extension,
	const std::string& typeStr)
{
	if (_stricmp(extension.c_str(), ".hlsl") == 0)
	{
		if (typeStr == "MaterialShader")
		{
			return AssetType::MaterialShader;
		}

	}

	return AssetType::Unknown;
}