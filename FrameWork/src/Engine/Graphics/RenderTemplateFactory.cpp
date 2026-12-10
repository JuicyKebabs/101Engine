#include "RenderTemplateFactory.h"

#include "Engine/Actor/Actor.h"
#include "Engine/Core/Context/Context.h"
#include "Engine/Core/Debug/Debug.h"
#include "Engine/Scene/SceneBase.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/RenderAssetResources.h"
#include "Renderer/Renderer.h"

SubmeshRenderTemplate MakeSubmeshRenderTemplate(
	const EngineContext& context,
	const GeometryInfo& geometry,
	bool screen)
{
	SubmeshRenderTemplate renderTemplate;
	renderTemplate.meshDesc.meshHandle = geometry.geometry;
	renderTemplate.localToModel = geometry.localToModel;
	renderTemplate.materialDesc.textureHandle = geometry.texture;
	renderTemplate.materialDesc.screen = screen;

	if (context.pRenderAssets)
	{
		renderTemplate.shaderMaterial = context.pRenderAssets->MakeMeshMaterial(screen, geometry.texture);
	}

	if (context.pRenderer)
	{
		rendering::GeometryData snapshot;
		const auto queried = context.pRenderer->GetGeometryData(geometry.geometry, snapshot);

		if (queried.IsSuccess() && snapshot.hasBounds)
		{
			renderTemplate.meshDesc.boundsCenter = snapshot.boundsCenter;
			renderTemplate.meshDesc.boundsRadius = snapshot.boundsRadius;
			renderTemplate.meshDesc.boundsRevision = snapshot.revision;
		}
	}

	return renderTemplate;
}

SubmeshRenderTemplate PrepareSubmeshRenderTemplate(
	const EngineContext& context,
	SceneBase& scene,
	const GeometryInfo& geometry,
	bool screen)
{
	auto renderTemplate = MakeSubmeshRenderTemplate(context, geometry, screen);

	if (context.pRenderAssets)
	{
		renderTemplate.materialDesc.handle =
			context.pAssetManager->RegisterSceneMaterial(
				scene,
				renderTemplate.shaderMaterial);
	}

	return renderTemplate;
}

bool MeshMaterialReference::TrySet(Actor* owner, const AssetReference<MaterialAsset>& reference)
{
	SceneBase* scene = owner ? owner->GetOwner() : nullptr;

	if (scene && reference.IsResolved())
	{
		return Acquire(*scene, reference.GetGuid());
	}

	m_reference = reference;

	if (reference.HasValue())
	{
		m_reference.SetGuid(reference.GetGuid());
	}

	m_handle = {};
	m_boundScene = nullptr;

	return true;
}

bool MeshMaterialReference::Resolve(Actor* owner, SceneBase& scene)
{
	if (!m_reference.HasValue())
	{
		return true;
	}

	if (!owner || owner->GetOwner() != &scene)
	{
		return false;
	}

	Acquire(scene, m_reference.GetGuid());
	return true;
}

bool MeshMaterialReference::Acquire(SceneBase& scene, const Guid& guid)
{
	if (m_boundScene == &scene && m_reference.GetGuid() == guid)
	{
		return true;
	}

	const EngineContext* context = scene.GetEngineContext();

	if (!context || !context->pAssetManager)
	{
		return false;
	}

	const auto registration = context->pAssetManager->RegisterSceneMaterialAsset(scene, guid);

	if (!registration.result.IsSuccess())
	{
		DBG("MeshMaterialReference: Failed to acquire material asset %s: %s", guid.ToString().c_str(), registration.result.message.c_str());
		return false;
	}

	AssetReferenceValue resolved;
	resolved.guid = guid;
	resolved.expectedType = AssetType::Material;
	resolved.resolved = true;

	m_reference.SetValue(resolved);
	m_handle = registration.handle;
	m_boundScene = &scene;

	return true;
}

rendering::MaterialHandle MeshMaterialReference::ForDraw(const SceneBase& scene) const
{
	if (m_boundScene == &scene)
	{
		return m_handle;
	}

	return {};
}