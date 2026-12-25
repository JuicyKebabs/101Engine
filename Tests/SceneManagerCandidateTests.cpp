#include "Engine/Actor/Actor.h"
#include "Engine/Actor/ActorFactory.h"
#include "Engine/Actor/ActorTag.h"
#include "Engine/Component/Behavior.h"
#include "Engine/Component/Camera.h"
#include "Engine/Core/Context/Context.h"
#include "Engine/Core/GUID/GuidGenerator.h"
#include "Engine/Core/Reflection/PropertyMetadata.h"
#include "Engine/Scene/ComponentRegistry.h"
#include "Engine/Scene/SceneBase.h"
#include "Engine/Scene/SceneManager.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MetaFile.h"
#include <fstream>
#include <functional>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>

struct SceneManagerAssetTestAccess
{
	static bool InvalidateClip(AssetManager& assets, AnimationClipAssetHandle handle)
	{
		return assets.m_animationClips.Destroy(handle).IsSuccess();
	}

	static bool IsExplicit(const AssetManager& assets, const Guid& guid)
	{
		return assets.m_explicitAssets.contains(guid);
	}
};

namespace
{
	int failures = 0;

	void Check(bool condition, const char* name)
	{
		if (condition) std::cout << "[PASS] " << name << '\n';
		else { ++failures; std::cerr << "[FAIL] " << name << '\n'; }
	}

	class RedirectOnDestroy final : public Behavior
	{
	public:
		explicit RedirectOnDestroy(std::string destination)
			: m_destination(std::move(destination))
		{
		}

		static inline int destroyCount = 0;

		void Destroy() override
		{
			++destroyCount;
			ChangeScene(m_destination);
		}

	private:
		std::string m_destination;
	};

	void RegisterRedirectComponent()
	{
		TypeMetadataBuilder<RedirectOnDestroy> builder("SceneManagerRedirectOnDestroyET13");
		ComponentRegistry::Get().RegisterGameComponent(
			"SceneManagerRedirectOnDestroyET13",
			[]() -> Component* { return new RedirectOnDestroy("SceneC"); },
			typeid(RedirectOnDestroy), std::make_unique<TypeMetadata>(*builder.Build()));
	}

	struct ManagedScene
	{
		std::unique_ptr<SceneBase> scene;
		const CameraInfo* cameraInfo = nullptr;
	};

	ManagedScene MakeScene(EngineContext& context, const char* name,
		const char* redirectOnDestroy = nullptr)
	{
		ManagedScene result;
		result.scene = std::make_unique<SceneBase>();
		result.scene->Initialize(context);

		auto cameraOwned = ActorFactory::CreateActor(
			ActorType::Camera, Actor::InitDesc(true, ActorTags::MainCamera, name));
		Camera* camera = cameraOwned->GetComponentByClass<Camera>();
		result.scene->AddRootActor(std::move(cameraOwned));
		result.scene->GetCameraSystem()->SetMainCamera(camera);
		result.cameraInfo = result.scene->GetCameraSystem()->GetCameraInfo();

		if (redirectOnDestroy)
		{
			auto actor = ActorFactory::CreateEmptyActor(
				Actor::InitDesc(true, TAG_NONE, "RedirectOnDestroy"));
			actor->AddComponent<RedirectOnDestroy>(redirectOnDestroy);
			result.scene->AddRootActor(std::move(actor));
		}
		return result;
	}

	class TransitionClips final : public Behavior
	{
	public:
		AnimationClipSlots clips;
		std::function<void()> onDestroy;

		void Destroy() override
		{
			if (onDestroy)
			{
				onDestroy();
			}
		}
	};

	void RegisterTransitionClips()
	{
		TypeMetadataBuilder<TransitionClips> builder("TransitionClips");
		builder.Property("clips", &TransitionClips::clips).Optional();
		ComponentRegistry::Get().RegisterGameComponent(
			"TransitionClips", []() -> Component* { return new TransitionClips(); },
			typeid(TransitionClips), std::make_unique<TypeMetadata>(*builder.Build()));
	}

	struct ClipDirectory
	{
		std::filesystem::path path = std::filesystem::temp_directory_path() /
			("101Transition-" + GuidGenerator::Generate().ToString());

		ClipDirectory()
		{
			std::filesystem::create_directories(path);
			Write("old.animclip");
			Write("shared.animclip");
			Write("next.animclip");
			std::ofstream(path / "broken.animclip") << "{";

			for (const auto* name : {"old.animclip", "shared.animclip", "next.animclip", "broken.animclip"})
			{
				Check(MetaFile::Save((path / name).string(), GuidGenerator::Generate()),
					"Write transition clip metadata");
			}
		}

		void Write(const char* name) const
		{
			AnimationClip clip;
			clip.sourceModelGuid = GuidGenerator::Generate();
			std::ofstream(path / name) << SerializeAnimationClip(clip);
		}

		~ClipDirectory()
		{
			std::error_code error;
			std::filesystem::remove_all(path, error);
		}
	};

	TransitionClips* AddClips(SceneBase& scene, const Guid& first, const Guid& second)
	{
		auto actor = ActorFactory::CreateEmptyActor(Actor::InitDesc(true, TAG_NONE, "Clips"));
		auto* component = actor->AddComponent<TransitionClips>();
		component->clips.slots.push_back({"first", first});
		component->clips.slots.push_back({"second", second});
		scene.AddRootActor(std::move(actor));
		return component;
	}

	enum class TransitionCase { Success, PreloadFailure, CleanupFailure };

	void TestAssetTransition(TransitionCase scenario)
	{
		ClipDirectory files;
		AssetManager assets;
		EngineContext context;
		context.pAssetManager = &assets;
		int finalizations = 0;
		SceneManager manager;

		if (!assets.Initialize(files.path.string(), nullptr, nullptr))
		{
			Check(false, "Initialize transition catalog");
			return;
		}

		const auto* oldEntry = assets.GetAssetEntryByPath("old.animclip");
		const auto* sharedEntry = assets.GetAssetEntryByPath("shared.animclip");
		const auto* nextEntry = assets.GetAssetEntryByPath("next.animclip");
		const auto* brokenEntry = assets.GetAssetEntryByPath("broken.animclip");

		if (!oldEntry || !sharedEntry || !nextEntry || !brokenEntry)
		{
			Check(false, "Catalog contains all transition clips");
			return;
		}

		const Guid oldId = oldEntry->guid;
		const Guid sharedId = sharedEntry->guid;
		const Guid nextId = nextEntry->guid;
		const Guid brokenId = brokenEntry->guid;
		auto source = MakeScene(context, "SourceCamera");
		auto target = MakeScene(context, "TargetCamera");
		auto* sourceClips = AddClips(*source.scene, oldId, sharedId);
		AddClips(*target.scene, nextId,
			scenario == TransitionCase::PreloadFailure ? brokenId : sharedId);
		auto* sourceScene = source.scene.get();
		auto* targetScene = target.scene.get();
		manager.RegisterScene("Source", std::move(source.scene));
		manager.RegisterScene("Target", std::move(target.scene));
		manager.SetInitialScene("Source");
		manager.Initialize(context);

		const auto oldHandle = assets.FindLoadedAsset<AnimationClipAssetHandle>(oldId);
		const auto sharedHandle = assets.FindLoadedAsset<AnimationClipAssetHandle>(sharedId);

		if (!oldHandle || !sharedHandle || assets.IsLoaded(nextId))
		{
			Check(false, "Initial scene loads only its own clips");
			manager.Finalize();
			return;
		}

		sourceClips->onDestroy = [&]
		{
			++finalizations;
			Check(assets.FindAssetContent(*oldHandle) && assets.IsLoaded(nextId),
				"Old and new clips coexist during source teardown");

			if (scenario == TransitionCase::CleanupFailure)
			{
				// Leave a stale handle in the GUID index so registry destruction fails.
				Check(SceneManagerAssetTestAccess::InvalidateClip(assets, *oldHandle),
					"Invalidate the old registry slot before cleanup");
			}
		};

		Check(manager.ReserveChangeScene("Target"), "Reserve target scene");
		manager.Update(0.0f);

		if (scenario == TransitionCase::PreloadFailure)
		{
			Check(manager.GetCurrentScene() == sourceScene &&
				manager.GetCurrentSceneName() == "Source" && finalizations == 0,
				"Malformed clip cancels the transition before source teardown");
			Check(assets.FindAssetContent(*oldHandle) && assets.FindAssetContent(*sharedHandle) &&
				assets.IsLoaded(nextId) && !assets.IsLoaded(brokenId),
				"Failed preload preserves source handles and caches the successful partial load");
			files.Write("broken.animclip");
			manager.Update(0.0f);
			Check(manager.GetCurrentScene() == sourceScene && finalizations == 0,
				"Repairing the clip does not retry a cancelled reservation");
		}
		else
		{
			Check(manager.GetCurrentScene() == targetScene && manager.GetCurrentSceneName() == "Target" &&
				manager.GetCameraInfo() == target.cameraInfo && finalizations == 1,
				"Target is published and source is finalized exactly once");
			Check(assets.IsLoaded(nextId) &&
				assets.FindLoadedAsset<AnimationClipAssetHandle>(sharedId) == sharedHandle &&
				assets.FindAssetContent(*sharedHandle),
				"Target retains the shared clip and loads its own clip");

			if (scenario == TransitionCase::CleanupFailure)
			{
				Check(assets.IsLoaded(oldId) && !assets.FindAssetContent(*oldHandle) &&
					!SceneManagerAssetTestAccess::IsExplicit(assets, oldId),
					"Failed cleanup leaves the rejected entry after the retention set changes");
				manager.Update(0.0f);
				Check(manager.GetCurrentScene() == targetScene && finalizations == 1,
					"Cleanup failure keeps the target active on the next update");
			}
			else
			{
				Check(!assets.IsLoaded(oldId) && !assets.FindAssetContent(*oldHandle),
					"Successful replacement removes the source-only clip and invalidates its handle");
			}
		}

		manager.Finalize();
	}

	void TestCandidateFailureAndTeardownReservationIsolation()
	{
		EngineContext context;
		SceneManager manager;
		ManagedScene sceneA = MakeScene(context, "CameraA", "SceneC");
		ManagedScene sceneB = MakeScene(context, "CameraB");
		ManagedScene sceneC = MakeScene(context, "CameraC");
		SceneBase* sceneBAddress = sceneB.scene.get();
		const CameraInfo* cameraB = sceneB.cameraInfo;

		manager.RegisterScene("SceneA", std::move(sceneA.scene));
		manager.RegisterScene("SceneB", std::move(sceneB.scene));
		manager.RegisterScene("SceneC", std::move(sceneC.scene));
		manager.SetInitialScene("SceneA");
		manager.Initialize(context);

		RedirectOnDestroy::destroyCount = 0;
		manager.ReserveChangeScene("SceneB");
		manager.Update(0.0f);
		Check(RedirectOnDestroy::destroyCount == 1,
			"Successful candidate swap finalizes the prior Scene exactly once");
		Check(manager.GetCameraInfo() == cameraB,
			"Successful candidate swap publishes the selected Scene");
		Check(manager.GetCurrentSceneName() == "SceneB",
			"A reserved transition retains its selected Scene name after reservation cleanup");

		manager.Update(0.0f);
		Check(manager.GetCameraInfo() == cameraB,
			"Prior Scene teardown cannot reserve an unintended follow-up transition");

		manager.SetViewportSize(800, 450);
		const std::filesystem::path missingPath = std::filesystem::temp_directory_path() /
			("101SceneManagerMissing-" + GuidGenerator::Generate().ToString() + ".scene");
		manager.RegisterSceneFile("BrokenScene", missingPath.string());
		manager.ReserveChangeScene("BrokenScene");
		manager.Update(0.0f);
		Check(manager.GetCameraInfo() == cameraB && manager.GetCurrentSceneName() == "SceneB" &&
			sceneBAddress->GetViewportSize().x == 800.0f &&
			sceneBAddress->GetViewportSize().y == 450.0f,
			"File candidate failure preserves the current Scene and viewport");

		manager.ReserveChangeScene("RegisteredLater");
		manager.Update(0.0f);
		ManagedScene registeredLater = MakeScene(context, "LateCamera");
		manager.RegisterScene("RegisteredLater", std::move(registeredLater.scene));
		manager.Update(0.0f);
		Check(manager.GetCameraInfo() == cameraB,
			"A missing Scene name completes its failed reservation without retrying");

		manager.ReserveChangeScene("SceneC");
		manager.Update(0.0f);
		manager.Finalize();
	}
}

int main()
{
	RegisterRedirectComponent();
	TestCandidateFailureAndTeardownReservationIsolation();
	RegisterTransitionClips();
	TestAssetTransition(TransitionCase::Success);
	TestAssetTransition(TransitionCase::PreloadFailure);
	TestAssetTransition(TransitionCase::CleanupFailure);
	ComponentRegistry::Get().UnregisterAllGameComponents();
	return failures ? 1 : 0;
}
