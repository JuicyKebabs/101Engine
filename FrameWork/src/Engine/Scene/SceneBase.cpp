#include "SceneBase.h"
#include "Engine/ActorImprint/ActorImprintSystem.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Core/Debug/Debug.h"
#include "Engine/Component/SpotLightComponent.h"
#include "Engine/Component/TransformConversion.h"
#include "Engine/UI/UIRenderer.h"

#include <unordered_set>
#include <cmath>

// Constructor
SceneBase::SceneBase()
{
	m_pCameraSystem = std::make_unique<CameraSystem>(this);
	m_pRenderSystem = std::make_unique<RenderSystem>(this);
	m_pAnimationSystem = std::make_unique<AnimationSystem>();
	m_pCollisionSystem = std::make_unique<CollisionSystem>();
}

// Destructor
SceneBase::~SceneBase()
{
	// Imprint records pin App-owned definitions until their Actors are gone.
	// Complete ordinary lifecycle teardown even when a host relies on RAII.
	if (m_unpublishedCandidate)
	{
		DiscardUnpublishedCandidate();
	}
	else if (!m_isFinalized)
	{
		Finalize();
	}

	if (!m_deferAssetRelease && m_pEngineContext && m_pEngineContext->pAssetManager)
	{
		// Component instances are already destroyed. A copied Handle never
		// kept these registrations alive; the Scene record did.
		m_pEngineContext->pAssetManager->ReleaseScene(this);
	}
}

// Initialization
void SceneBase::Initialize(EngineContext& context)
{
	m_pEngineContext = &context;
}

// Post-update (for late update)
void SceneBase::PreUpdate(float deltaTime)
{
	if (m_actorBatchActive || m_unpublishedCandidate)
	{
		return;
	}

	m_actorPool.ForEach([deltaTime](Actor* actor)
		{
			if (!actor->IsActive() || actor->IsDestroyed())
			{
				return;
			}

			actor->PreUpdate(deltaTime);
		});
}

// Update
void SceneBase::Update(float deltaTime)
{
	if (m_actorBatchActive || m_unpublishedCandidate)
	{
		return;
	}

	m_actorPool.ForEach([deltaTime](Actor* actor)
		{
			if (!actor->IsActive() || actor->IsDestroyed())
			{
				return;
			}

			actor->Update(deltaTime);
		});

	// Flush transforms recursively from root actors
	m_actorPool.ForEach([this](Actor* actor)
		{
			if (!actor->IsActive() || actor->IsDestroyed())
			{
				return;
			}

			if (!actor->GetParentHandle().IsNull())
			{
				return; // only recurse from roots to maintain correct order
			}

			actor->FlushTransform();
		});
}

// Late update
void SceneBase::LateUpdate(float deltaTime)
{
	if (m_actorBatchActive || m_unpublishedCandidate)
	{
		return;
	}

	m_actorPool.ForEach([deltaTime](Actor* actor)
		{
			if (!actor->IsActive() || actor->IsDestroyed())
			{
				return;
			}

			actor->LateUpdate(deltaTime);
		});

	// Flush transforms/collider
	m_actorPool.ForEach([this](Actor* actor)
		{
			if (!actor->IsActive() || actor->IsDestroyed())
			{
				return;
			}

			if (!actor->GetParentHandle().IsNull())
			{
				return;
			}

			actor->FlushTransform();
			actor->FlushColliderTransforms();
		});

	// Check colliders
	m_pCollisionSystem->CheckColliders();

	// Update collision system
	m_pCollisionSystem->CheckCollisions();

	//Flush camera parameters to update camera information
	if (m_pCameraSystem)
	{
		m_pCameraSystem->Flush(deltaTime);
	}

	// Update animation system
	if (m_pAnimationSystem)
	{
		m_pAnimationSystem->ProcessAnimation(deltaTime);
	}

	// Clean up destroyed actors at the end of the frame
	CollectDestroyedActors();
}

// Render
rendering::Result SceneBase::AppendRenderData(
	rendering::FrameRenderData& frame,
	const rendering::ViewOutput& output,
	const CameraInfo* overrideCameraInfo,
	RenderViewPolicy viewPolicy,
	rendering::ViewId sceneViewId,
	rendering::ViewId overlayViewId)
{
	const CameraInfo* camera = overrideCameraInfo ? overrideCameraInfo : m_pCameraSystem->GetCameraInfo();
	m_pRenderSystem->FlushRegisters();

	// No Camera is still a valid background + Screen UI Frame. Only World and
	// Shadow are omitted by extraction; Renderer owns final Render/Present.
	return m_pRenderSystem->AppendFrame(
		frame,
		output,
		camera,
		viewPolicy,
		sceneViewId,
		overlayViewId,
		static_cast<std::uint32_t>(m_viewportSize.x),
		static_cast<std::uint32_t>(m_viewportSize.y),
		m_directionalLight);
}

// Finalization
void SceneBase::Finalize()
{
	if (m_actorBatchActive)
	{
		return;
	}

	if (m_isFinalized)
	{
		return;
	}

	m_isFinalized = true;

	// Internal teardown bypasses normal mutation policy and recursive traversal.
	m_actorPool.ForEach([this](Actor* actor) {
		actor->MarkForDestruction();
		m_actorPool.Destroy(actor->GetHandle());
	});

	CollectDestroyedActors();

	m_pCollisionSystem->ClearColliders();
}

void SceneBase::DiscardUnpublishedCandidate() noexcept
{
	if (!m_unpublishedCandidate)
	{
		return;
	}

	// The unpublished objects never entered the lifecycle. Releasing their
	// ownership directly mirrors SceneActorBatch's failed-candidate teardown.
	// Keep definition pins alive until every C++ object has been destroyed.
	m_unpublishedCommitActors.clear();
	m_actorPool.m_slots.clear();
	m_actorPool.m_freeIndices.clear();
	m_actorGuidMap.clear();
	m_actorHandleGuidMap.clear();

	if (m_imprintInstances.m_system)
	{
		for (const auto& [root, record] : m_imprintInstances.m_instances)
		{
			(void)root;
			m_imprintInstances.m_system->ReleaseInstance(record.imprint);
		}
	}

	m_imprintInstances.m_instances.clear();
	m_imprintInstances.m_members.clear();
	m_imprintInstances.m_system = nullptr;
	m_unpublishedCandidate = false;
}

const std::vector<Actor*>& SceneBase::PrepareUnpublishedCandidateForCommit()
{
	if (!m_unpublishedCandidate)
	{
		m_unpublishedCommitActors.clear();
		return m_unpublishedCommitActors;
	}

	m_unpublishedCommitActors = GetAllActors();
	PrepareComponentPublication(m_unpublishedCommitActors);

	for (Actor* actor : m_unpublishedCommitActors)
	{
		if (actor)
		{
			actor->PrepareComponentsForAttach();
		}
	}

	return m_unpublishedCommitActors;
}

void SceneBase::PublishUnpublishedCandidate() noexcept
{
	if (!m_unpublishedCandidate)
	{
		return;
	}

	m_unpublishedCandidate = false;
	{
		StructuralMutationScope mutationScope(this);

		for (Actor* actor : m_unpublishedCommitActors)
		{
			if (actor)
			{
				actor->AttachComponents();
			}
		}
	}
	m_unpublishedCommitActors.clear();
}

void SceneBase::EditorUpdate(float deltaTime)
{
	if (m_actorBatchActive || m_unpublishedCandidate)
	{
		return;
	}

	// Reflect changes of the transform
	m_actorPool.ForEach([](Actor* actor)
	{
		if (!actor->IsActive() || actor->IsDestroyed())
		{
			return;
		}

		if (!actor->GetParentHandle().IsNull())
		{
			return;
		}

		actor->FlushTransform();
	});

	// Synchronize collider transforms with the updated transforms
	m_actorPool.ForEach([](Actor* actor)
	{
		if (!actor->IsActive() || actor->IsDestroyed())
		{
			return;
		}

		if (!actor->GetParentHandle().IsNull())
		{
			return;
		}

		actor->FlushColliderTransforms();
	});

	// Reflect changes made to scene camera components.
	if (m_pCameraSystem)
	{
		m_pCameraSystem->Flush(0.0f);
	}

	// Finalize delayed Actor destruction requested by editor commands.
	CollectDestroyedActors();
}

Actor* SceneBase::AddRootActor(std::unique_ptr<Actor> actor)
{
	if (!CanAddRootActor())
	{
		DBG("Scene structural operation was rejected.");
		return nullptr;
	}

	return RegisterActor(std::move(actor), ActorHandle::Null(), /*applyUIConstraints=*/true);
}

bool SceneBase::EnableSingleRootClosedSubtreePolicy()
{
	if (m_structurePolicy == SceneStructurePolicy::SingleRootClosedSubtree)
	{
		return true;
	}

	if (m_actorBatchActive || m_isFinalized || !m_imprintInstances.GetInstances().empty())
	{
		return false;
	}

	const auto roots = GetRootActors();

	if (roots.size() != 1 || !roots.front() || roots.front()->IsDestroyed())
	{
		return false;
	}

	m_structurePolicy = SceneStructurePolicy::SingleRootClosedSubtree;
	return true;
}

Actor* SceneBase::AddChildActor(std::unique_ptr<Actor> actor, ActorHandle parentHandle)
{
	if (!CanAddChildActor(ResolveActor(parentHandle)))
	{
		DBG("Scene structural operation was rejected.");
		return nullptr;
	}

	return RegisterActor(std::move(actor), parentHandle, /*applyUIConstraints=*/true);
}

Actor* SceneBase::RegisterActor(std::unique_ptr<Actor> actor, ActorHandle parentHandle, bool applyUIConstraints)
{
	if (m_actorBatchActive)
	{
		return nullptr;
	}

	if (!actor)
	{
		return nullptr;
	}

	// Ensure the actor has exactly one Transform-family component
	if (actor->CountComponentFamily(ComponentFamily::Transform) != 1)
	{
		DBG("SceneBase::RegisterActor: Actor '%s' must have exactly one Transform-family component.",
			actor->GetName().c_str());
		return nullptr;
	}

	Guid guid = actor->GetGuid();

	// Check if the actor's Guid is valid
	if (!guid.IsValid())
	{
		DBG("SceneBase::RegisterActor: Actor has an invalid Guid.");
		return nullptr;
	}

	// Check if the actor's Guid is already registered
	if (m_actorGuidMap.find(guid) != m_actorGuidMap.end())
	{
		DBG("SceneBase::RegisterActor: Duplicate Actor Guid: %s", guid.ToString().c_str());
		return nullptr;
	}

	// Check if the parent handle is valid (if not null)
	if (!parentHandle.IsNull() && !m_actorPool.IsValid(parentHandle))
	{
		DBG("SceneBase::RegisterActor: Parent handle is invalid.");
		return nullptr;
	}

	// Check if the parent actor is pending destruction
	if (!parentHandle.IsNull())
	{
		Actor* parent = m_actorPool.Resolve(parentHandle);

		if (!parent || parent->IsDestroyed())
		{
			DBG("SceneBase::RegisterActor: Parent is pending destruction.");
			return nullptr;
		}
	}

	// Set this scene as the owner of the actor
	actor->SetOwner(this);

	// Register the actor in the ActorPool
	const ActorHandle handle = m_actorPool.Register(std::move(actor));

	if (handle.IsNull())
	{
		DBG("SceneBase::RegisterActor: Failed to register actor in ActorPool.");
		return nullptr;
	}

	// Register handle and guid in the maps
	m_actorGuidMap.emplace(guid, handle);
	m_actorHandleGuidMap.emplace(handle, guid);

	// Resolve the actor pointer from the handle
	Actor* registered = m_actorPool.Resolve(handle);

	// Set the parent handle if provided
	if (registered && !parentHandle.IsNull())
	{
		registered->SetParentHandle(parentHandle);
	}

	// Apply UI hierarchy constraints if requested
	if (registered && applyUIConstraints)
	{
		Canvas* governingCanvas = FindClosestCanvas(registered->GetParent());

		if (!ApplyUIHierarchyConstraints(registered, governingCanvas))
		{
			DBG("SceneBase::RegisterActor: Failed to apply UI hierarchy constraints.");
		}
	}

	// Normal registration already has its final hierarchy and UI constraints.
	// Restored actors are attached after the complete hierarchy is rebuilt.
	if (registered && applyUIConstraints)
	{
		registered->AttachComponents();
	}

	return registered;
}

Actor* SceneBase::RegisterRestoredActor(std::unique_ptr<Actor> actor)
{
	return RegisterActor(std::move(actor), ActorHandle::Null(), /*applyUIConstraints=*/false);
}

void SceneBase::CollectDestroyedActors()
{
	StructuralMutationScope mutationScope(this);
	// ActorPool owns the final OnDestroy + release step. All hierarchy-aware
	// destruction requests have already been marked through RemoveActor().
	const auto collectedHandles = m_actorPool.CollectGarbage();
	m_imprintInstances.OnActorsCollected(collectedHandles);

	for (const ActorHandle& handle : collectedHandles)
	{
		auto it = m_actorHandleGuidMap.find(handle);

		if (it == m_actorHandleGuidMap.end())
		{
			continue;
		}

		m_actorGuidMap.erase(it->second);
		m_actorHandleGuidMap.erase(it);
	}
}

void SceneBase::OnActorComponentAdded(Actor* actor, Component* component)
{
	if (!actor || !component || actor->GetOwner() != this || actor->IsDestroyed())
	{
		return;
	}

	// Check if added component affects the UI hierarchy (Canvas or RendererComponent)
	const bool affectsUIHierarchy =
		dynamic_cast<Canvas*>(component) != nullptr ||
		dynamic_cast<RendererComponent*>(component) != nullptr;

	if (!affectsUIHierarchy)
	{
		return;
	}

	// Get the governing canvas in the hierarchy for the actor (if any)
	Canvas* governingCanvas = FindClosestCanvas(actor->GetParent());

	// Reapply UI hierarchy constraints for the actor and its descendants
	if (!ApplyUIHierarchyConstraints(actor, governingCanvas))
	{
		DBG("SceneBase::OnActorComponentAdded: Failed to reapply UI hierarchy constraints for Actor '%s'.",
			actor->GetName().c_str());
	}
}

Component* SceneBase::AddActorComponentImmediate(
	Actor* actor,
	std::unique_ptr<Component> component,
	std::size_t occurrenceIndex
)
{
	if (!component)
	{
		DBG("Structural operation rejected: InvalidComponent.");
		return nullptr;
	}

	if (!CanAddComponent(actor, typeid(*component)))
	{
		DBG("Scene structural operation was rejected.");
		return nullptr;
	}

	if (occurrenceIndex > actor->GetComponentsByExactType(typeid(*component)).size())
	{
		DBG("Structural operation rejected: InvalidComponent.");
		return nullptr;
	}

	StructuralMutationScope mutationScope(this);
	Component* added = actor->AddComponentImmediate(
		std::move(component),
		occurrenceIndex
	);

	if (!added)
	{
		return nullptr;
	}

	OnActorComponentAdded(actor, added);
	added->OnAttach();

	return added;
}

bool SceneBase::RemoveActorComponentImmediate(Actor* actor, Component* component)
{
	if (!CanRemoveComponent(actor, component))
	{
		DBG("Scene structural operation was rejected.");
		return false;
	}

	StructuralMutationScope mutationScope(this);

	// Check if given component affects the UI hierarchy (Canvas or RendererComponent)
	const bool affectsUIHierarchy =
		dynamic_cast<Canvas*>(component) != nullptr ||
		dynamic_cast<RendererComponent*>(component) != nullptr;

	// Remove the component from the actor immediately
	if (!actor->RemoveComponentImmediate(component))
	{
		return false;
	}

	// Apply UI hierarchy constraints for the actor if necessary
	if (affectsUIHierarchy)
	{
		Canvas* governingCanvas = FindClosestCanvas(actor->GetParent());

		if (!ApplyUIHierarchyConstraints(actor, governingCanvas))
		{
			DBG("SceneBase::RemoveActorComponentImmediate: Failed to reapply UI hierarchy constraints for Actor '%s'.",
				actor->GetName().c_str());
		}
	}

	return true;
}

bool SceneBase::ReparentActor(Actor* actor, Actor* newParent)
{
	if (!CanReparent(actor, newParent))
	{
		DBG("Scene structural operation was rejected.");
		return false;
	}

	StructuralMutationScope mutationScope(this);

	if (!ReparentActorInternal(actor, newParent, /*applyUIConstraints=*/true))
	{
		DBG("Structural operation rejected: UIConstraintViolation.");
		return false;
	}

	return true;
}

bool SceneBase::RestoreParentRelationship(Actor* actor, Actor* newParent)
{
	return ReparentActorInternal(actor, newParent, /*applyUIConstraints=*/false);
}

bool SceneBase::ReparentActorInternal(Actor* actor, Actor* newParent, bool applyUIConstraints)
{
	if (!actor || actor->GetOwner() != this)
	{
		DBG("SceneBase::ReparentActor: Actor does not belong to this scene.");
		return false;
	}

	if (actor->IsDestroyed())
	{
		DBG("SceneBase::ReparentActor: Actor '%s' is pending destruction.", actor->GetName().c_str());
		return false;
	}

	if (newParent)
	{
		if (newParent->GetOwner() != this)
		{
			DBG("SceneBase::ReparentActor: New parent does not belong to this scene.");
			return false;
		}

		if (newParent->IsDestroyed())
		{
			DBG("SceneBase::ReparentActor: New parent '%s' is pending destruction.", newParent->GetName().c_str());
			return false;
		}

		if (newParent == actor)
		{
			DBG("SceneBase::ReparentActor: Actor cannot be parented to itself.");
			return false;
		}
	}

	// Get handle of the new parent (or null if newParent is nullptr)
	const ActorHandle newParentHandle = newParent ? newParent->GetHandle() : ActorHandle::Null();

	if (actor->GetParentHandle() == newParentHandle)
	{
		return true; // No change needed
	}

	// Check for hierarchy cycle
	if (WouldCreateHierarchyCycle(actor, newParent))
	{
		DBG("SceneBase::ReparentActor: Reparenting Actor '%s' would create a hierarchy cycle.",
			actor->GetName().c_str());
		return false;
	}

	// Update the parent handle of the actor
	actor->SetParentHandle(newParentHandle);

	// Changing the parent changes the world transform of the complete subtree
	// even though none of its local transform parameters have changed.
	// Mark it dirty before applying UI constraints because transform conversion
	// may need to update geometry using the new parent hierarchy.
	if (Transform* transform = actor->GetComponentByClass<Transform>())
	{
		transform->MarkDirty();
	}

	// Apply UI hierarchy constraints if requested
	if (applyUIConstraints)
	{
		Canvas* governingCanvas = FindClosestCanvas(newParent);

		if (!ApplyUIHierarchyConstraints(actor, governingCanvas))
		{
			DBG("SceneBase::ReparentActor: Failed to apply UI hierarchy constraints for Actor '%s'.",
				actor->GetName().c_str());
			return false;
		}
	}

	return true;
}

bool SceneBase::SetCanvasRenderMode(Canvas* canvas, CanvasRenderMode renderMode)
{
	if (m_actorBatchActive)
	{
		return false;
	}

	if (!canvas)
	{
		DBG("SceneBase::SetCanvasRenderMode: Canvas is null.");
		return false;
	}

	const int modeValue = static_cast<int>(renderMode);

	if (modeValue < 0 || modeValue >= static_cast<int>(CanvasRenderMode::Max))
	{
		DBG("SceneBase::SetCanvasRenderMode: Invalid render mode.");
		return false;
	}

	Actor* owner = canvas->GetOwner();

	if (!owner || owner->GetOwner() != this)
	{
		DBG("SceneBase::SetCanvasRenderMode: Canvas does not belong to an actor in this scene.");
		return false;
	}

	if (owner->IsDestroyed())
	{
		DBG("SceneBase::SetCanvasRenderMode: Canvas owner '%s' is pending destruction.", owner->GetName().c_str());
		return false;
	}

	Canvas* topmostCanvas = FindTopmostCanvas(owner);

	if (topmostCanvas != canvas)
	{
		DBG("SceneBase::SetCanvasRenderMode: Nested Canvas '%s' inherits its topmost Canvas render mode.",
			owner->GetName().c_str());
		return false;
	}

	// Set the render mode of the topmost canvas
	if (!CanApplyUIHierarchy(
		owner,
		nullptr,
		owner,
		renderMode))
	{
		return false;
	}

	StructuralMutationScope mutationScope(this);
	canvas->SetAuthoredRenderMode(renderMode);

	// Apply UI hierarchy constraints
	if (!ApplyUIHierarchyConstraints(owner, nullptr))
	{
		DBG("SceneBase::SetCanvasRenderMode: Failed to apply UI hierarchy constraints.");
		return false;
	}

	return true;
}

bool SceneBase::SetCanvasReferenceSize(Canvas* canvas, const Vector2& referenceSize)
{
	if (!canvas)
	{
		DBG("SceneBase::SetCanvasReferenceSize: Canvas is null.");
		return false;
	}

	if (!std::isfinite(referenceSize.x) ||
		!std::isfinite(referenceSize.y) ||
		referenceSize.x <= 0.0f ||
		referenceSize.y <= 0.0f)
	{
		DBG("SceneBase::SetCanvasReferenceSize : Invalid reference size.");
		return false;
	}

	Actor* owner = canvas->GetOwner();

	if (!owner || owner->GetOwner() != this)
	{
		DBG("SceneBase::SetCanvasReferenceSize: Canvas does not belong to an actor in this scene.");
		return false;
	}

	if (owner->IsDestroyed())
	{
		DBG("SceneBase::SetCanvasReferenceSize: Canvas owner '%s' is pending destruction.", owner->GetName().c_str());
		return false;
	}

	// Set the reference size of the canvas
	canvas->SetReferenceSize(referenceSize);

	// Mark all RectTransform under this canvas as dirty
	// to update their layout based on the new reference size
	MarkRectTransformHierarchyDirty(owner);

	return true;
}

bool SceneBase::SetCanvasScaleMode(Canvas* canvas, CanvasScaleMode scaleMode)
{
	if (!canvas)
	{
		return false;
	}

	// Validate the scale mode
	if (scaleMode < CanvasScaleMode::ConstantPixelSize ||
		scaleMode >= CanvasScaleMode::Max)
	{
		return false;
	}

	// Get Actor owner of the canvas and validate it
	Actor* owner = canvas->GetOwner();

	if (!owner ||
		owner->GetOwner() != this ||
		owner->IsDestroyed())
	{
		return false;
	}

	// Set the scale mode of the canvas and
	// mark all RectTransform under this canvas as dirty
	canvas->SetScaleMode(scaleMode);
	MarkRectTransformHierarchyDirty(owner);

	return true;
}

bool SceneBase::SetCanvasMatchWidthOrHeight(Canvas* canvas, float match)
{
	// Validate the input parameters
	if (!canvas || !std::isfinite(match))
	{
		return false;
	}

	if (match < 0.0f || match > 1.0f)
	{
		return false;
	}

	// Get Actor owner of the canvas and validate it
	Actor* owner = canvas->GetOwner();

	if (!owner ||
		owner->GetOwner() != this ||
		owner->IsDestroyed())
	{
		return false;
	}

	// Set the match width or height of the canvas and
	// mark all RectTransform under this canvas as dirty
	canvas->SetMatchWidthOrHeight(match);
	MarkRectTransformHierarchyDirty(owner);

	return true;
}

void SceneBase::SetViewportSize(UINT width, UINT height)
{
	if (width == 0 || height == 0)
	{
		return;
	}

	Vector2 newSize(static_cast<float>(width), static_cast<float>(height));

	if (m_viewportSize == newSize)
	{
		return;
	}

	// Update the viewport size
	m_viewportSize = newSize;

	for (Actor* actor : GetAllActors())
	{
		if (!actor || actor->IsDestroyed())
		{
			continue;
		}

		Canvas* canvas = actor->GetComponentByClass<Canvas>();

		// Find the topmost canvas whose render mode is screen-space
		if (!canvas)
		{
			continue;
		}

		if (FindTopmostCanvas(actor) != canvas)
		{
			continue;
		}

		if (canvas->GetRenderMode() != CanvasRenderMode::ScreenSpace)
		{
			continue;
		}

		// Mark all RectTransform under this canvas as dirty
		// to update their layout based on the new viewport size
		MarkRectTransformHierarchyDirty(actor);
	}
}

bool SceneBase::WouldCreateHierarchyCycle(const Actor* actor, const Actor* newParent) const
{
	if (!actor || !newParent)
	{
		return false;
	}

	std::unordered_set<const Actor*> visited;	// Collection of the actors which have been already visited in the traversal.

	// Traverse up the hierarchy from the new parent to check for cycles
	for (const Actor* current = newParent; current; current = current->GetParent())
	{
		// Reaching the target actor means the proposed parent is its descendant
		if (current == actor)
		{
			return true;
		}

		// Re-visiting an ancestor means the existing hierarchy is already cyclic
		if (!visited.insert(current).second)
		{
			return true;
		}
	}

	return false;
}

bool SceneBase::EnsureActorTransformKind(Actor* actor, TransformKind requiredKind)
{
	if (!actor || actor->GetOwner() != this)
	{
		DBG("SceneBase::EnsureActorTransformKind: Actor does not belong to this scene.");
		return false;
	}

	if (actor->IsDestroyed())
	{
		DBG("SceneBase::EnsureActorTransformKind: Actor '%s' is pending destruction.", actor->GetName().c_str());
		return false;
	}

	// Get the current transform from the actor
	Transform* currentTransform = actor->GetComponentByClass<Transform>();

	if (!currentTransform)
	{
		DBG("SceneBase::EnsureActorTransformKind: Actor '%s' has no Transform-family component.",
			actor->GetName().c_str());
		return false;
	}

	// Skip when trying to convert to the same kind
	if (TransformConversion::GetKind(*currentTransform) == requiredKind)
	{
		return true;
	}

	if (m_imprintInstances.FindMember(actor->GetHandle()))
	{
		return false;
	}

	// Build a chain of transforms from the root to the target actor
	std::vector<Transform*> transformChain;

	for (Actor* current = actor; current; current = current->GetParent())
	{
		Transform* transform = current->GetComponentByClass<Transform>();

		if (!transform)
		{
			DBG("SceneBase::EnsureActorTransformKind: Actor '%s' has no Transform-family component.",
				current->GetName().c_str());
			return false;
		}

		transformChain.push_back(transform);
	}

	// Update from the root toward the target actor
	for (auto it = transformChain.rbegin(); it != transformChain.rend(); ++it)
	{
		(*it)->UpdateGeometry();
	}

	// Capture the snapshot of the current transform
	const TransformSnapshot snapshot = TransformConversion::Capture(*currentTransform);

	// Create a new transform of the required kind from the snapshot
	std::unique_ptr<Transform> converted = TransformConversion::Create(requiredKind, snapshot);

	if (!converted)
	{// In case of conversion fails
		DBG("SceneBase::EnsureActorTransformKind: Failed to convert Actor '%s' transform.", actor->GetName().c_str());
		return false;
	}

	// Try to replace with the new transform in the actor
	if (!actor->ReplaceTransformComponent(std::move(converted)))
	{
		DBG("SceneBase::EnsureActorTransformKind: Failed to replace Actor '%s' transform.", actor->GetName().c_str());
		return false;
	}

	return true;
}

Canvas* SceneBase::FindTopmostCanvas(Actor* actor) const
{
	Canvas* topmostCanvas = nullptr;

	// Traverse up the hierarchy from the actor to find the topmost Canvas component
	for (Actor* current = actor; current; current = current->GetParent())
	{
		Canvas* canvas = current->GetComponentByClass<Canvas>();

		if (canvas)
		{
			topmostCanvas = canvas;
		}
	}

	return topmostCanvas;
}

Canvas* SceneBase::FindClosestCanvas(Actor* actor) const
{
	Canvas* closestCanvas = nullptr;

	// Traverse up the hierarchy from the actor to find the closest Canvas component
	for (Actor* current = actor; current; current = current->GetParent())
	{
		Canvas* canvas = current->GetComponentByClass<Canvas>();

		if (canvas)
		{
			closestCanvas = canvas;
			break;
		}
	}

	return closestCanvas;
}

bool SceneBase::ApplyUIHierarchyConstraints(
	Actor* root,
	Canvas* governingCanvas,
	bool allowTransformConversion,
	Actor** outInvalidActor)
{
	if (outInvalidActor)
	{
		*outInvalidActor = nullptr;
	}

	if (!root)
	{
		return false;
	}

	// Iterative traversal also serves deep Imprint candidates without stack growth.
	std::vector<std::pair<Actor*, Canvas*>> pending{ { root, governingCanvas } };

	while (!pending.empty())
	{
		auto [actor, governing] = pending.back();
		pending.pop_back();
		Canvas* actorCanvas = actor->GetComponentByClass<Canvas>();

		if (actorCanvas)
		{
			if (governing)
			{
				actorCanvas->SetInheritedRenderMode(governing->GetRenderMode());
			}
			else
			{
				actorCanvas->RestoreAuthoredRenderMode();
			}
		}

		const auto requiredKind = RequiredUITransformKind(
			governing != nullptr,
			actorCanvas ? std::optional(actorCanvas->GetRenderMode()) : std::nullopt);
		const bool definitionOwned = m_imprintInstances.FindMember(actor->GetHandle()) != nullptr;

		if (allowTransformConversion && !definitionOwned)
		{
			if (!EnsureActorTransformKind(actor, requiredKind))
			{
				if (outInvalidActor)
				{
					*outInvalidActor = actor;
				}

				return false;
			}
		}
		else
		{
			const Transform* transform = actor->GetComponentByClass<Transform>();

			if (!transform || TransformConversion::GetKind(*transform) != requiredKind)
			{
				if (outInvalidActor)
				{
					*outInvalidActor = actor;
				}

				return false;
			}
		}

		if (auto* renderer = actor->GetComponentByClass<RendererComponent>())
		{
			renderer->SetGoverningCanvas(governing);
		}

		const auto children = actor->GetDirectChildren();

		for (auto it = children.rbegin(); it != children.rend(); ++it)
		{
			pending.emplace_back(*it, actorCanvas ? actorCanvas : governing);
		}
	}

	return true;
}

bool SceneBase::ApplyAllUIHierarchyConstraints(Actor** outInvalidActor)
{
	if (outInvalidActor)
	{
		*outInvalidActor = nullptr;
	}

	for (Actor* root : GetRootActors())
	{
		if (!ApplyUIHierarchyConstraints(
			root,
			nullptr,
			true,
			outInvalidActor))
		{
			return false;
		}
	}

	return true;
}

void SceneBase::MarkRectTransformHierarchyDirty(Actor* root)
{
	if (!root)
	{
		return;
	}

	// Mark the RectTransform of the root actor as dirty if it exists
	if (RectTransform* rectTransform = root->GetComponentByClass<RectTransform>())
	{
		rectTransform->MarkDirty();
	}

	// Mark children dirty recursively
	for (Actor* child : root->GetDirectChildren())
	{
		MarkRectTransformHierarchyDirty(child);
	}
}

bool SceneBase::RollbackRestoredActors(const std::vector<ActorHandle>& restoredHandles)
{
	bool succeeded = true;

	// Detach all restored actors from their parents
	for (auto it = restoredHandles.rbegin(); it != restoredHandles.rend(); ++it)
	{
		Actor* actor = m_actorPool.Resolve(*it);

		if (!actor)
		{
			DBG("SceneBase::RollbackRestoredActors: Failed to resolve a restored Actor.");
			succeeded = false;
			continue;
		}

		// Reset the parent handle to null to detach the actor from its parent
		actor->SetParentHandle(ActorHandle::Null());
	}

	// Remove all restored actors from the scene and discard them from the ActorPool
	for (auto it = restoredHandles.rbegin(); it != restoredHandles.rend(); ++it)
	{
		const ActorHandle handle = *it;
		Actor* actor = m_actorPool.Resolve(handle);

		if (!actor)
		{
			succeeded = false;
			continue;
		}

		// Get name for logging purposes
		const std::string actorName = actor->GetName();

		// Preserve identity before releasing the ActorPool slot.
		const Guid guid = actor->GetGuid();

		// Discard the actor from the ActorPool
		if (!m_actorPool.DiscardUninitialized(handle))
		{
			DBG("SceneBase::RollbackRestoredActors: Failed to discard Actor '%s'.", actorName.c_str());
			succeeded = false;
			continue;
		}

		// Remove Guid mappings only after the ActorPool release succeeds.
		m_actorGuidMap.erase(guid);
		m_actorHandleGuidMap.erase(handle);
	}

	return succeeded;
}

void SceneBase::PrepareComponentPublication(const std::vector<Actor*>& actors)
{
	std::size_t componentCount = 0;

	for (Actor* actor : actors)
	{
		if (actor)
		{
			componentCount += actor->GetAllComponents().size();
		}
	}

	m_pRenderSystem->PrepareRegistrationCapacity(componentCount);
	m_pCollisionSystem->PrepareRegistrationCapacity(componentCount);

	for (Actor* actor : actors)
	{
		if (actor)
		{
			if (Canvas* canvas = actor->GetComponentByClass<Canvas>())
			{
				canvas->PrepareRegistrationCapacity(componentCount);
			}
		}
	}
}

void SceneBase::PrepareRenderingComponentAttachment(
	const Actor& actor,
	const Component& component,
	std::size_t upperBound)
{
	if (dynamic_cast<const SpotLightComponent*>(&component))
	{
		m_pRenderSystem->PrepareSpotLightRegistrationCapacity(upperBound);
		return;
	}

	const auto* renderer = dynamic_cast<const RendererComponent*>(&component);

	if (!renderer)
	{
		return;
	}

	// Prepare the capacity for the renderer in the render system
	m_pRenderSystem->PrepareRegistrationCapacity(*renderer, upperBound);

	if (!dynamic_cast<const UIRenderer*>(renderer))
	{
		return;
	}

	// Prepare the capacity of ui list in the governing canvas and the current canvas
	Canvas* current = renderer->GetGoverningCanvas();
	Canvas* governing = FindClosestCanvas(actor.GetParent());

	if (current)
	{
		current->PrepareRegistrationCapacity(upperBound);
	}

	if (governing && governing != current)
	{
		governing->PrepareRegistrationCapacity(upperBound);
	}
}
