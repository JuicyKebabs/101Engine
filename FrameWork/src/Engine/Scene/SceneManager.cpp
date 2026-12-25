#include "SceneManager.h"

#include "SceneLoader.h"
#include "Engine/Actor/Actor.h"
#include "Engine/Component/Component.h"
#include "Engine/Core/Reflection/PropertyMetadata.h"
#include "Engine/Scene/ComponentRegistry.h"
#include "Engine/Core/Debug/Debug.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MetaFile.h"
#include "Engine/Core/Path/PathManager.h"

#include <filesystem>
#include <exception>
#include <typeindex>
#include <unordered_set>
#include <vector>

namespace
{

rendering::Result PrepareSceneAssets(
	SceneBase& scene,
	AssetManager& assetManager,
	std::vector<Guid>& desiredAssets)
{
	std::unordered_set<Guid> seen;

	// Lambda to load an asset and record it as desired.
	const auto load =
		[&](const Guid& guid, AssetType expectedType) -> rendering::Result
		{
			if (!guid.IsValid() || expectedType == AssetType::Scene)
			{
				return {};
			}

			const auto* entry = assetManager.GetAssetEntry(guid);

			if (!entry || (expectedType != AssetType::Unknown && entry->type != expectedType))
			{
				rendering::Result failure;
				failure.succeeded = false;
				failure.message = "Missing or incompatible scene asset: " + guid.ToString();
				return failure;
			}

			if (entry->type == AssetType::Scene || !seen.insert(guid).second)
			{
				return {};
			}

			auto loaded = assetManager.LoadAsset(guid);

			if (!loaded.result.IsSuccess())
			{
				loaded.result.message = guid.ToString() + ": " + loaded.result.message;
				return std::move(loaded.result);
			}

			desiredAssets.push_back(guid);
			return {};
		};

	// Load all asset references in the scene's components.
	for (Actor* actor : scene.GetAllActors())
	{
		// Get all components of the actor.
		for (Component* component : actor->GetAllComponents())
		{
			const std::type_index type = typeid(*component);

			// Metadata has already been registered at startup.
			const auto* metadata = ComponentRegistry::Get().GetMetadata(type);

			if (!metadata)
			{
				continue;
			}

			const auto* object = dynamic_cast<const void*>(component);

			// Get all properties of the component and check for asset references.
			for (const auto& property : metadata->GetProperties())
			{
				// Cast the type erased property to a enumeration of its logical type.
				const auto kind = property.GetLogicalType();

				// Asset reference and animation clip are only
				// property types that requires loaded assets.
				if (!property.GetSerializationMetadata() ||
					(kind != PropertyLogicalType::AssetReference &&
					 kind != PropertyLogicalType::AnimationClipSlots))
				{
					continue;
				}

				// Read the property value to get specific asset references.
				PropertyValue value;

				if (!property.Read(type, object, value))
				{
					rendering::Result failure;
					failure.succeeded = false;
					failure.message = "Could not read an asset reference on component ";
					failure.message += type.name();
					return failure;
				}

				if (const auto* reference = std::get_if<AssetReferenceValue>(&value))
				{
					// Load the asset referenced by the component property.
					auto result = load(reference->guid, reference->expectedType);

					if (!result.IsSuccess())
					{
						return result;
					}
				}
				else if (const auto* clips = std::get_if<AnimationClipSlots>(&value))
				{
					// Load all animation clips referenced by the component.
					for (const auto& clip : clips->slots)
					{
						auto result = load(clip.clipAssetId, AssetType::AnimationClip);

						if (!result.IsSuccess())
						{
							return result;
						}
					}
				}
			}
		}
	}

	return {};
}

}

void SceneManager::RegisterScene(const std::string& name, std::unique_ptr<SceneBase> scene)
{
	if (name.empty() || !scene || GetSceneElement(name))
	{
		return;
	}

	SceneElement element;
	element.name = name;
	element.pSceneBase = std::move(scene);
	m_sceneElements.push_back(std::move(element));
}

bool SceneManager::RegisterSceneAsset(const std::string& name, const Guid& sceneAssetGuid)
{
	if (name.empty() || !sceneAssetGuid.IsValid() || GetSceneElement(name) || GetSceneElement(sceneAssetGuid))
	{
		return false;
	}

	if (m_context.pAssetManager && !ValidateSceneAsset(sceneAssetGuid))
	{
		return false;
	}

	SceneElement element;
	element.name = name;
	element.source = SceneElement::Source::Asset;
	element.sceneAssetGuid = sceneAssetGuid;
	m_sceneElements.push_back(std::move(element));
	return true;
}

bool SceneManager::RegisterSceneFile(const std::string& name, const std::string& scenePath)
{
	const std::string resolved = std::filesystem::path(scenePath).is_absolute()
		? scenePath : PathManager::Resolve(scenePath);
	const auto guid = MetaFile::TryLoad(resolved);
	return guid && RegisterSceneAsset(name, *guid);
}

void SceneManager::SetInitialScene(const std::string& name)
{
	m_currentSceneName = name;
	m_currentSceneAssetGuid = {};
}

bool SceneManager::SetInitialScene(const Guid& sceneAssetGuid)
{
	if (!sceneAssetGuid.IsValid())
	{
		return false;
	}

	m_currentSceneName.clear();
	m_currentSceneAssetGuid = sceneAssetGuid;
	return true;
}

void SceneManager::Initialize(EngineContext& context)
{
	m_context = context;

	if (m_currentSceneAssetGuid.IsValid())
	{
		ChangeScene(m_currentSceneAssetGuid);
	}
	else if (!m_currentSceneName.empty())
	{
		ChangeScene(m_currentSceneName);
	}
}

void SceneManager::PreUpdate(float deltaTime)
{
	if (m_pCurrentScene)
	{
		m_pCurrentScene->PreUpdate(deltaTime);
	}
}

void SceneManager::Update(float deltaTime)
{
	if (m_pCurrentScene)
	{
		m_pCurrentScene->Update(deltaTime);
	}

	if (!m_sceneChangeReserved)
	{
		return;
	}

	if (m_reservedSceneAssetGuid.IsValid())
	{
		ChangeScene(m_reservedSceneAssetGuid);
	}
	else
	{
		ChangeScene(m_reservedSceneName);
	}
}

void SceneManager::LateUpdate(float deltaTime)
{
	if (m_pCurrentScene)
	{
		m_pCurrentScene->LateUpdate(deltaTime);
	}
}

void SceneManager::Finalize()
{
	if (m_pCurrentScene)
	{
		m_pCurrentScene->Finalize();
	}

	for (auto& element : m_sceneElements)
	{
		element.pSceneBase.reset();
	}

	m_pCurrentScene = nullptr;
	m_currentSceneName.clear();
	m_currentSceneAssetGuid = {};
	ClearReservation();
}

bool SceneManager::ReserveChangeScene(const std::string& name)
{
	if (!GetSceneElement(name))
	{
		return false;
	}

	m_sceneChangeReserved = true;
	m_reservedSceneName = name;
	m_reservedSceneAssetGuid = {};
	return true;
}

bool SceneManager::ReserveChangeScene(const Guid& sceneAssetGuid)
{
	if (!ValidateSceneAsset(sceneAssetGuid))
	{
		return false;
	}

	m_sceneChangeReserved = true;
	m_reservedSceneName.clear();
	m_reservedSceneAssetGuid = sceneAssetGuid;
	return true;
}

bool SceneManager::ReserveChangeScene(const AssetReference<SceneAsset>& sceneAsset)
{
	return sceneAsset.HasValue() && ReserveChangeScene(sceneAsset.GetGuid());
}

void SceneManager::ChangeScene(const std::string& name)
{
	SceneElement* element = GetSceneElement(name);

	if (!element)
	{
		DBG("SceneManager: Scene '%s' not found", name.c_str());
		ClearReservation();
		return;
	}

	ChangeScene(*element);
}

void SceneManager::ChangeScene(const Guid& sceneAssetGuid)
{
	if (!ValidateSceneAsset(sceneAssetGuid))
	{
		DBG("SceneManager: Scene asset '%s' is unavailable or has the wrong type.", sceneAssetGuid.ToString().c_str());
		ClearReservation();
		return;
	}

	SceneElement* element = GetSceneElement(sceneAssetGuid);

	if (!element)
	{
		const AssetEntry* entry = m_context.pAssetManager->GetAssetEntry(sceneAssetGuid);
		SceneElement candidate;
		candidate.name = entry->relativePath;
		candidate.source = SceneElement::Source::Asset;
		candidate.sceneAssetGuid = sceneAssetGuid;
		m_sceneElements.push_back(std::move(candidate));
		element = &m_sceneElements.back();
	}

	ChangeScene(*element);
}

void SceneManager::ChangeScene(SceneElement& element)
{
	std::unique_ptr<SceneBase> loadedScene;

	if (element.source == SceneElement::Source::Asset)
	{
		if (!ValidateSceneAsset(element.sceneAssetGuid))
		{
			ClearReservation();
			return;
		}

		const std::string path = m_context.pAssetManager->GetAssetPath(element.sceneAssetGuid);
		SceneLoadOptions options;
		options.deferPublish = true;
		SceneLoadResult load = SceneLoader::LoadCandidate(path, m_context, options);

		if (!load)
		{
			DBG(
				"SceneManager: Failed to load scene from '%s' at '%s': %s",
				path.c_str(),
				load.error.path.c_str(),
				load.error.message.c_str());
			ClearReservation();
			return;
		}

		loadedScene = std::move(load.scene);
	}
	else if (!element.pSceneBase)
	{
		DBG("SceneManager: Runtime scene '%s' is not initialized.", element.name.c_str());
		ClearReservation();
		return;
	}

	SceneBase* nextScene = loadedScene ? loadedScene.get() : element.pSceneBase.get();
	auto* assets = m_context.pAssetManager;
	std::vector<Guid> desiredAssets;

	// Keep the current scene's handles alive until the candidate is ready.
	if (assets)
	{
		try
		{
			const auto prepared = PrepareSceneAssets(*nextScene, *assets, desiredAssets);

			if (!prepared.IsSuccess())
			{
				DBG("SceneManager: Failed to prepare assets for '%s': %s",
					element.name.c_str(), prepared.message.c_str());
				ClearReservation();
				return;
			}
		}
		catch (const std::exception& error)
		{
			DBG("SceneManager: Failed to prepare assets for '%s': %s",
				element.name.c_str(), error.what());
			ClearReservation();
			return;
		}
	}

	nextScene->SetSceneManager(this);
	nextScene->SetViewportSize(m_viewportWidth, m_viewportHeight);
	SceneBase* previousCurrent = m_pCurrentScene;
	std::unique_ptr<SceneBase> replacedTarget;
	std::string nextName = element.name;
	const Guid nextGuid = element.source == SceneElement::Source::Asset ? element.sceneAssetGuid : Guid{};

	if (loadedScene)
	{
		replacedTarget = std::move(element.pSceneBase);
		element.pSceneBase = std::move(loadedScene);
		nextScene = element.pSceneBase.get();
	}

	// All failure-prone load/resolve/validation/storage preparation has ended.
	// From here, current points to T even while S's ending callbacks run.
	m_currentSceneName.swap(nextName);
	m_currentSceneAssetGuid = nextGuid;
	m_pCurrentScene = nextScene;
	ClearReservation();

	if (previousCurrent && previousCurrent != nextScene)
	{
		previousCurrent->Finalize();

		for (auto& previousElement : m_sceneElements)
		{
			if (previousElement.pSceneBase.get() == previousCurrent)
			{
				previousElement.pSceneBase.reset();
				break;
			}
		}

		if (replacedTarget.get() == previousCurrent)
		{
			replacedTarget.reset();
		}
	}

	if (replacedTarget && replacedTarget.get() != previousCurrent)
	{
		replacedTarget->Finalize();
		replacedTarget.reset();
	}

	// The old scene is gone. Cleanup failures must not prevent publication.
	if (assets)
	{
		try
		{
			const auto cleanup = assets->ReplaceLoadedAsset(desiredAssets);

			if (!cleanup.IsSuccess())
			{
				DBG("SceneManager: Asset cleanup failed after switching to '%s': %s",
					m_currentSceneName.c_str(), cleanup.message.c_str());
			}
		}
		catch (const std::exception& error)
		{
			DBG("SceneManager: Asset cleanup failed after switching to '%s': %s",
				m_currentSceneName.c_str(), error.what());
		}
	}

	// Finalize hooks must not be able to enqueue an unintended follow-up transition.
	ClearReservation();

	// T's publication does not mean GPU upload completion or OnStart completion.
	// Never interleave ordinary Update/Render into this transition sequence.
	nextScene->PublishUnpublishedCandidate();
	DBG("SceneManager: Changed to scene '%s'", m_currentSceneName.c_str());
}

void SceneManager::ClearReservation()
{
	m_sceneChangeReserved = false;
	m_reservedSceneName.clear();
	m_reservedSceneAssetGuid = {};
}

bool SceneManager::ValidateSceneAsset(const Guid& sceneAssetGuid) const
{
	if (!sceneAssetGuid.IsValid() || !m_context.pAssetManager)
	{
		return false;
	}

	const AssetEntry* entry = m_context.pAssetManager->GetAssetEntry(sceneAssetGuid);
	return entry && entry->type == AssetType::Scene;
}

SceneElement* SceneManager::GetSceneElement(const std::string& name)
{
	for (auto& element : m_sceneElements)
	{
		if (element.name == name)
		{
			return &element;
		}
	}

	return nullptr;
}

SceneElement* SceneManager::GetSceneElement(const Guid& sceneAssetGuid)
{
	for (auto& element : m_sceneElements)
	{
		if (element.source == SceneElement::Source::Asset && element.sceneAssetGuid == sceneAssetGuid)
		{
			return &element;
		}
	}

	return nullptr;
}

const CameraInfo* SceneManager::GetCameraInfo()
{
	if (!m_pCurrentScene)
	{
		return nullptr;
	}

	auto cameraSystem = m_pCurrentScene->GetCameraSystem();

	if (!cameraSystem)
	{
		DBG("Error: Current scene does not have a camera system. Unable to retrieve camera information.");
		return nullptr;
	}

	return cameraSystem->GetCameraInfo();
}

void SceneManager::SetViewportSize(UINT width, UINT height)
{
	if (width == 0 || height == 0)
	{
		return;
	}

	m_viewportWidth = width;
	m_viewportHeight = height;

	if (m_pCurrentScene)
	{
		m_pCurrentScene->SetViewportSize(width, height);
	}
}
