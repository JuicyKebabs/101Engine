#include "RenderSystem.h"
#include "Engine/Actor/ActorHierarchyActivity.h"
#include "Engine/Scene/SceneBase.h"
#include "Engine/Actor/Actor.h"
#include "Engine/Component/MeshRenderer.h"
#include "Engine/Component/SkinnedMeshRenderer.h"
#include "Engine/Component/SpotLightComponent.h"
#include "Engine/Component/Transform.h"
#include "Engine/Component/SpriteRenderer.h"
#include "Engine/UI/UIRenderer.h"
#include "Engine/UI/Canvas.h"
#include "Engine/Resource/RenderAssetResources.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace
{

template<class ComponentType>
void RegisterOnce(std::vector<ComponentType*>& values, ComponentType* component)
{
	if (component && std::find(values.begin(), values.end(), component) == values.end())
	{
		values.push_back(component);
	}
}

template<class ComponentType>
void UnregisterValue(std::vector<ComponentType*>& values, ComponentType* component)
{
	std::erase(values, component);
}

enum class SourceKind { Mesh, SkinnedMesh, Sprite, UI };

// Temporal structure to track the source of a submitted object for rendering.
struct SubmissionSource
{
	RendererComponent* component = nullptr;	// Pointer to thre source component that submitted the object.
	SourceKind kind = SourceKind::Mesh;		// The kind of the source component (Mesh, SkinnedMesh, Sprite, or UI).
	bool screen = false;					// Whether the submission is for screen space rendering.
	std::vector<std::uint32_t> orderPath;	// The order path for rendering.
};

std::optional<Vector4> LocalQuadTransform(
	const ComponentMaterialState& material,
	const std::vector<rendering::MaterialParameter>& overrides)
{
	const auto parameterOverride = std::ranges::find(
		overrides, "LocalQuadTransform", &rendering::MaterialParameter::name);

	if (parameterOverride != overrides.end())
	{
		if (const auto* value = std::get_if<Vector4>(&parameterOverride->value))
		{
			return *value;
		}

		// Leave the bounds unset so the Renderer can diagnose the override.
		return std::nullopt;
	}

	for (const auto& parameter : material.description.parameters)
	{
		if (parameter.name == "LocalQuadTransform")
		{
			if (const auto* value = std::get_if<Vector4>(&parameter.value))
			{
				return *value;
			}
		}
	}

	Vector4 identity;
	identity.x = 1;
	identity.y = 1;
	return identity;
}

// Frobenius norm bounds the maximum stretch, including shear. 
// For Billboard, retain a sphere around the Actor origin so rotating an off-center pivot for
// Camera A/B cannot move Geometry outside a Camera-independent submitted bound.
void SetWorldBounds(
	rendering::RenderObject& object,
	Vector3 localCenter,
	float localRadius,
	std::uint64_t revision,
	const Matrix4x4& world)
{
	// Calculate the stretch factor of the world matrix to scale the local radius
	double stretchSquared = 0;

	for (std::size_t row = 0; row < 3; ++row)
	{
		for (std::size_t column = 0; column < 3; ++column)
		{
			const double value = world.m[row][column];
			stretchSquared += value * value;	// Sum of squares of the 3x3 upper-left submatrix (ignoring translation)
		}
	}

	Vector3 center;
	double radius = localRadius;

	// Considering the billboard mode if needed.
	if (object.billboard == rendering::BillboardMode::None)
	{
		center = world.TransformPoint(localCenter);
	}
	else
	{
		center = world.GetTranslation();
		radius += localCenter.Length();
	}

	radius *= std::sqrt(stretchSquared);

	if (!std::isfinite(radius) || radius > (std::numeric_limits<float>::max)())
	{
		return; // Missing Bounds safely disables culling; do not submit infinity.
	}

	rendering::BoundingSphere bounds;
	bounds.center = center;
	bounds.radius = std::nextafter(static_cast<float>(radius), (std::numeric_limits<float>::infinity)());

	if (!std::isfinite(bounds.radius))
	{
		return;
	}

	if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z))
	{
		return;
	}

	object.bounds = bounds;
	object.boundsGeometryRevision = revision;
}

}

void RenderSystem::Register(MeshRenderer* value) { RegisterOnce(m_meshRenderers, value); }
void RenderSystem::Register(SkinnedMeshRenderer* value) { RegisterOnce(m_skinnedMeshRenderers, value); }
void RenderSystem::Register(SpriteRenderer* value) { RegisterOnce(m_spriteRenderers, value); }
void RenderSystem::Register(UIRenderer* value) { RegisterOnce(m_uiRenderers, value); }
void RenderSystem::Register(SpotLightComponent* light) { RegisterOnce(m_spotLights, light); }
void RenderSystem::Unregister(MeshRenderer* value) { UnregisterValue(m_meshRenderers, value); }
void RenderSystem::Unregister(SkinnedMeshRenderer* value) { UnregisterValue(m_skinnedMeshRenderers, value); }
void RenderSystem::Unregister(SpriteRenderer* value) { UnregisterValue(m_spriteRenderers, value); }
void RenderSystem::Unregister(UIRenderer* value) { UnregisterValue(m_uiRenderers, value); }
void RenderSystem::Unregister(SpotLightComponent* light) { UnregisterValue(m_spotLights, light); }

void RenderSystem::PrepareRegistrationCapacity(std::size_t additionalComponents)
{
	// Preparation may allocate; OnAttach registration in the commit phase must
	// fit these capacities. The count includes all new Components conservatively.
	m_meshRenderers.reserve(m_meshRenderers.size() + additionalComponents);
	m_spriteRenderers.reserve(m_spriteRenderers.size() + additionalComponents);
	m_uiRenderers.reserve(m_uiRenderers.size() + additionalComponents);
	PrepareSpotLightRegistrationCapacity(additionalComponents);
}

void RenderSystem::PrepareRegistrationCapacity(const RendererComponent& renderer, std::size_t additionalRenderers)
{
	const auto reserve = [additionalRenderers](auto& registered)
		{
			registered.reserve(registered.size() + additionalRenderers);
		};

	if (dynamic_cast<const MeshRenderer*>(&renderer))
	{
		reserve(m_meshRenderers);
	}
	else if (dynamic_cast<const SkinnedMeshRenderer*>(&renderer))
	{
		reserve(m_skinnedMeshRenderers);
	}
	else if (dynamic_cast<const SpriteRenderer*>(&renderer))
	{
		reserve(m_spriteRenderers);
	}
	else if (dynamic_cast<const UIRenderer*>(&renderer))
	{
		reserve(m_uiRenderers);
	}
}

void RenderSystem::PrepareSpotLightRegistrationCapacity(std::size_t additionalLights)
{
	m_spotLights.reserve(m_spotLights.size() + additionalLights);
}

void RenderSystem::FlushRegisters()
{
	const auto flush = [](const auto& renderers)
	{
		for (auto* renderer : renderers)
		{
			if (!renderer)
			{
				continue;
			}

			Actor* actor = renderer ? renderer->GetOwner() : nullptr;
			const bool live = IsActorHierarchyActive(actor);

			if (live && !renderer->IsDestroyed())
			{
				renderer->Flush();
			}
		}
	};

	flush(m_meshRenderers);
	flush(m_spriteRenderers);
	flush(m_uiRenderers);
}

rendering::LightData RenderSystem::CollectLights(const DirectionalLight& directionalLight) const
{
	rendering::LightData lights;

	if (directionalLight.enabled)
	{
		rendering::DirectionalLight input;
		input.lightDirection[0] = directionalLight.direction.x;
		input.lightDirection[1] = directionalLight.direction.y;
		input.lightDirection[2] = directionalLight.direction.z;

		input.lightColor[0] = directionalLight.color.x * directionalLight.intensity;
		input.lightColor[1] = directionalLight.color.y * directionalLight.intensity;
		input.lightColor[2] = directionalLight.color.z * directionalLight.intensity;

		input.ambient[0] = directionalLight.ambient;
		input.ambient[1] = directionalLight.ambient;
		input.ambient[2] = directionalLight.ambient;
		lights.directionalLight = input;
	}

	lights.spotLights.reserve(m_spotLights.size());

	for (const SpotLightComponent* light : m_spotLights)
	{
		const Actor* actor = light->GetOwner();
		if (light->IsDestroyed() || !IsActorHierarchyActive(actor))
		{
			continue;
		}

		const Transform* transform = actor->GetComponentByClass<Transform>();
		if (!transform)
		{
			continue;
		}

		const Quaternion worldRotation = transform->GetWorldRotationQuat();
		rendering::SpotLight input;
		input.position = transform->GetWorldPosition();
		input.direction = worldRotation.RotateVector3(Vector3::Forward()).Normalized();
		input.color = light->GetColor();
		input.intensity = light->GetIntensity();
		input.range = light->GetRange();
		input.innerConeAngleDegrees = light->GetInnerConeAngle();
		input.outerConeAngleDegrees = light->GetOuterConeAngle();
		input.castShadows = light->GetCastShadow();
		input.shadowNearPlane = light->GetShadowNearPlane();
		input.shadowBias = light->GetShadowBias();
		lights.spotLights.push_back(input);
	}

	return lights;
}

rendering::Result RenderSystem::AppendFrame(
	rendering::FrameRenderData& frame,
	const rendering::ViewOutput& output,
	const CameraInfo* camera,
	const RenderViewPolicy& policy,
	rendering::ViewId sceneViewId,
	rendering::ViewId overlayViewId,
	std::uint32_t width,
	std::uint32_t height,
	const DirectionalLight& light)
{
	if (!m_scene || width == 0 || height == 0)
	{
		return { false, "RenderSystem: Scene or output extent is invalid." };
	}

	const EngineContext* context = m_scene->GetEngineContext();

	if (!context)
	{
		return { false, "RenderSystem: Engine context is unavailable." };
	}

	m_records.clear();

	const auto* meshShaders = context->pRenderAssets ? &context->pRenderAssets->MeshShaders() : nullptr;

	if (meshShaders)
	{
		frame.shadowPassShader = meshShaders->shadow;
	}

	const bool canvasPreview = policy.canvasPreview || policy.canvasViewRoot;
	Matrix4x4 worldToCanvas = Matrix4x4::Identity();

	if (policy.canvasViewRoot)
	{
		worldToCanvas = policy.canvasViewRoot->GetContentWorldMatrix().Inverse();
	}

	std::vector<SubmissionSource> sources;

	const auto gather = [&](const auto& renderers, SourceKind kind)
	{
		for (auto* renderer : renderers)
		{
			if (!renderer)
			{
				continue;
			}

			Actor* actor = renderer->GetOwner();
			const bool liveActor = IsActorHierarchyActive(actor);

			if (!liveActor || renderer->IsDestroyed())
			{
				continue;
			}

			if (!renderer->IsVisible() || !renderer->IsConfigured())
			{
				continue;
			}

			// Update the stored information for the current renderer component before submitting.
			if (!renderer->SynchronizeRenderResources())
			{
				return false;
			}

			const RenderSpace space = renderer->GetRenderSpace();

			// Do not submit SkinnedMeshRenderer for Canvas preview or non-world space rendering.
			if (kind == SourceKind::SkinnedMesh && (canvasPreview || space != RenderSpace::World))
			{
				continue;
			}

			if (policy.canvasViewRoot)
			{
				if (!policy.canvasViewRoot->ContainsRenderer(renderer))
				{
					continue;
				}
			}
			else
			{
				const bool excludeWorld = policy.renderSpaceFilter == RenderSpaceFilter::ScreenOnly && space == RenderSpace::World;
				const bool excludeScreen = policy.renderSpaceFilter == RenderSpaceFilter::WorldOnly && space == RenderSpace::Screen;

				if (excludeWorld || excludeScreen)
				{
					continue;
				}
			}

			SubmissionSource source;
			source.component = renderer;
			source.kind = kind;
			source.screen = canvasPreview || space == RenderSpace::Screen;

			if (!source.screen && !camera)
			{
				continue;
			}

			if (source.screen)
			{
				source.orderPath = renderer->BuildCanvasSortPath();
			}

			sources.push_back(std::move(source));
		}

		return true;
	};

	//------------------------------------------------------------------------------------------------
	// 1. Gather all the renderers and their submission sources for the current frame.
	//------------------------------------------------------------------------------------------------
	if (!gather(m_meshRenderers, SourceKind::Mesh) ||
		!gather(m_skinnedMeshRenderers, SourceKind::SkinnedMesh) ||
		!gather(m_spriteRenderers, SourceKind::Sprite) ||
		!gather(m_uiRenderers, SourceKind::UI))
	{
		return { false, "RenderSystem: Could not gather renderable Components." };
	}

	//------------------------------------------------------------------------------------------------
	// 2. Sort the submission sources for rendering order.
	//	  World-Space submissions always precede Screen-Space submissions.
	//	  Screen-Space submissions are sorted by the order path to preserve Canvas hierarchy.
	//------------------------------------------------------------------------------------------------
	std::stable_sort(
		sources.begin(), sources.end(),
		[](const SubmissionSource& left, const SubmissionSource& right)
		{
			// World-Space submissions always precede Screen-Space submissions.
			if (left.screen != right.screen)
			{
				return !left.screen;
			}

			// For screen-space submissions, sort by the order path to preserve Canvas hierarchy.
			return left.screen && left.orderPath < right.orderPath;
		});

	//------------------------------------------------------------------------------------------------
	// 3. Construct the RenderViews for the current frame.
	//------------------------------------------------------------------------------------------------
	if (camera && !canvasPreview && policy.renderSpaceFilter != RenderSpaceFilter::ScreenOnly)
	{
		// Construct the main scene view for world-space rendering.
		rendering::RenderView sceneView;
		sceneView.id = sceneViewId;
		sceneView.output = output;
		sceneView.view = camera->viewMatrix;
		sceneView.projection = camera->projMatrix;
		sceneView.cameraPosition = camera->position;
		sceneView.exposure = 1.0f; // Default exposure; make it editable in the future.

		if (meshShaders)
		{
			sceneView.drawSettings.passShader = meshShaders->forward;
		}

		frame.views.push_back(sceneView);

		// Each submission shares one lighting snapshot across its Scene Views.
		frame.lights = CollectLights(light);
	}

	rendering::RenderView overlay;
	overlay.id = overlayViewId;
	overlay.kind = rendering::ViewKind::Overlay;
	overlay.output = output;

	if (meshShaders)
	{
		overlay.drawSettings.passShader = meshShaders->forward;
	}

	if (canvasPreview && camera)
	{// For Canvas preview, use the camera's view and projection matrices for the overlay view.
	 // (Common framework systemn should not familiar with the editor only concept honestly.....)
		overlay.view = camera->viewMatrix;
		overlay.projection = camera->projMatrix;
		overlay.cameraPosition = camera->position;
	}
	else
	{// For normal overlay view, use an orthographic projection that matches the viewport size.
		overlay.projection = Matrix4x4::CreateOrthographic(
			static_cast<float>(width),
			static_cast<float>(height),
			-1,
			100);

		if (camera)
		{
			overlay.cameraPosition = camera->position;
		}
	}

	// Always provide a background/Screen View, including no Main Camera.
	frame.views.push_back(overlay);

	//------------------------------------------------------------------------------------------------
	// 4. Append every submitted object to the RenderObject which Renderer requires for rendering.
	//------------------------------------------------------------------------------------------------
	// Lambda function to append a RenderObject to the frame and record its submission source.
	const auto append = [&](
		rendering::RenderObject object,
		const SubmissionSource& source,
		bool alphaMask)
	{
		// Set the view where the object will be rendered.
		object.targetViews.push_back(source.screen ? overlayViewId : sceneViewId);
		object.materialBinding.overrides = source.component->GetMaterialParameterOverrides();

		ExtractedObjectRecord record;
		record.objectIndex = frame.objects.size();
		record.actorGuid = source.component->GetOwner()->GetGuid();
		record.alphaMask = alphaMask;
		record.viewId = source.screen ? overlayViewId : sceneViewId;

		frame.objects.push_back(std::move(object));
		m_records.push_back(record);
	};

	// Static and skinned submissions share the same object construction.
	const auto appendMesh = [&](
		const SubmissionSource& source,
		const SubmeshRenderTemplate& renderTemplate,
		const Matrix4x4& actorWorld,
		rendering::BufferHandle paletteBuffer,
		rendering::MaterialHandle materialOverride)
		{
			rendering::RenderObject object;
			object.geometry = renderTemplate.meshDesc.meshHandle;

			// Applying the material override if provided,
			// otherwise use the material from the render template.
			if (materialOverride != rendering::MaterialHandle{})
			{
				object.materialBinding.handle = materialOverride;
			}
			else
			{
				object.materialBinding.handle = renderTemplate.materialDesc.handle;
			}

			object.world = renderTemplate.localToModel * actorWorld * worldToCanvas;
			object.tint = source.component->GetColor();
			object.castShadow = source.component->GetCastShadow() && !source.screen;
			object.drawRange.first = renderTemplate.meshDesc.startIndex;
			object.drawRange.baseVertex = renderTemplate.meshDesc.baseVertex;
			
			const bool skinned = paletteBuffer != rendering::BufferHandle{};

			if (meshShaders)
			{
				object.vertexFactoryBinding.handle = skinned ? meshShaders->skinnedMesh : meshShaders->staticMesh;
			}

			if (skinned)
			{// For skinned meshes, override the bone palette parameter with the current palette buffer.
				rendering::MaterialParameter palette;
				palette.name = "gBoneMatrices";
				palette.value = paletteBuffer;
				object.vertexFactoryBinding.overrides.push_back(palette);
			}

			// Only static meshes have a bound covering their submitted vertices here.
			if (!skinned && renderTemplate.meshDesc.boundsRevision != 0)
			{
				SetWorldBounds(
					object,
					renderTemplate.meshDesc.boundsCenter,
					renderTemplate.meshDesc.boundsRadius,
					renderTemplate.meshDesc.boundsRevision,
					object.world);
			}

			append(std::move(object), source, false);
		};

	CameraInfo emptyCamera;
	const CameraInfo& proxyCamera = camera ? *camera : emptyCamera;

	for (const SubmissionSource& source : sources)
	{
		// MeshRenderer submissions.
		if (source.kind == SourceKind::Mesh)
		{
			auto* renderer = static_cast<MeshRenderer*>(source.component);
			const auto& proxy = renderer->GetRenderProxy();
			const auto material = renderer->GetDrawMaterial(*m_scene);

			for (const auto& renderTemplate : renderer->GetRenderTemplates())
			{
				const rendering::BufferHandle noPalette;
				appendMesh(source, renderTemplate, proxy.common.worldMatrix, noPalette, material);
			}

			continue;
		}

		// SkinnedMeshRenderer submissions.
		if (source.kind == SourceKind::SkinnedMesh)
		{
			const auto* renderer = static_cast<const SkinnedMeshRenderer*>(source.component);
			const auto* transform = renderer->GetOwner()->GetComponentByClass<Transform>();
			const Matrix4x4 actorWorld = transform ? transform->GetWorldMatrix() : Matrix4x4::Identity();
			const auto material = renderer->GetDrawMaterial(*m_scene);

			// Update the skinned mesh's palette buffer with the current CPU palette before rendering.
			// Skinning palettes have already been built by the AnimationSystem and stored in the SkinnedMeshRenderer component.
			for (const auto& submesh : renderer->GetSubmeshes())
			{
				// Check if the buffer handle is set.
				const bool skinned = submesh.paletteBuffer != rendering::BufferHandle{};

				if (skinned)
				{
					if (!context->pRenderer)
					{
						return { false, "RenderSystem: Renderer is unavailable for palette upload." };
					}

					// Update the content of the GPU buffer with the current CPU palette for the submesh.
					auto uploaded =
						context->pRenderer->UpdateStructuredBuffer(
							submesh.paletteBuffer, 
							std::as_bytes(std::span(submesh.palette)));

					if (!uploaded.IsSuccess())
					{
						uploaded.message = "RenderSystem: Palette upload: " + uploaded.message;
						return uploaded;
					}
				}

				appendMesh(source, submesh.renderTemplate, actorWorld, submesh.paletteBuffer, material);
			}

			continue;
		}

		if (!context->pRenderAssets)
		{
			continue;
		}

		// SpriteRenderer and UIRenderer submissions are handled similarly,
		// as they both render quads with materials.
		const auto appendQuad = [&](
			const CommonRendererProxy& common,
			const ComponentMaterialState& material,
			rendering::BillboardMode billboard,
			bool castShadow)
		{
			Matrix4x4 world = common.worldMatrix * worldToCanvas;

			rendering::RenderObject object;
			object.geometry = context->pRenderAssets->Quad();	// Use built-in quad geometry for SpriteRenderer and UIRenderer.
			object.materialBinding.handle = material.handle;
			if (meshShaders && material.handle != rendering::MaterialHandle{})
			{
				object.vertexFactoryBinding.handle = meshShaders->staticMesh;
			}


			object.world = world;
			object.tint = common.color;
			object.billboard = billboard;
			object.castShadow = castShadow && !source.screen;
			
			// Set the world bounds for the quad based on the material's LocalQuadTransform parameter.
			if (context->pRenderer)
			{
				rendering::GeometryData snapshot;
				const auto queried = context->pRenderer->GetGeometryData(object.geometry, snapshot);

				if (queried.IsSuccess() && snapshot.hasBounds)
				{
					const auto local = LocalQuadTransform(material, source.component->GetMaterialParameterOverrides());

					if (local)
					{
						Vector3 center = snapshot.boundsCenter;
						center.x = center.x * local->x + local->z;
						center.y = center.y * local->y + local->w;
						const float localStretch = (std::max)({ std::abs(local->x), std::abs(local->y), 1.0f });

						SetWorldBounds(
							object,
							center,
							snapshot.boundsRadius * localStretch,
							snapshot.revision,
							world);
					}
				}
			}

			// Append the configured RenderObject to the frame.
			append(std::move(object), source, true);
		};

		if (source.kind == SourceKind::Sprite)
		{// SpriteRenderer submission.
			auto* renderer = static_cast<SpriteRenderer*>(source.component);
			const auto& proxy = renderer->GetRenderProxy(proxyCamera);
			const auto mode = static_cast<rendering::BillboardMode>(renderer->GetBillboardType());
			appendQuad(
				proxy.common,
				renderer->GetRenderTemplate().materialDesc,
				mode,
				renderer->GetCastShadow());
		}
		else
		{// UIRenderer submission.
			auto* renderer = static_cast<UIRenderer*>(source.component);
			const auto& proxy = renderer->GetRenderProxy();

			for (const UIRenderElement& element : renderer->GetRenderTemplate())
			{
				appendQuad(
					proxy.common,
					element.materialDesc,
					rendering::BillboardMode::None,
					false);
			}
		}
	}

	return {};
}
