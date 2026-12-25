#include "RenderTemplateFactory.h"

#include "Engine/Actor/Actor.h"
#include "Engine/Core/Context/Context.h"
#include "Engine/Core/Debug/Debug.h"
#include "Engine/Scene/SceneBase.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/RenderAssetResources.h"
#include "Renderer/Renderer.h"

#include <stdexcept>

struct ComponentMaterialState::Registration
{
	AssetManager& assets;
	std::optional<MaterialAssetHandle> handle;

	~Registration()
	{
		if (handle)
		{
			const auto result = assets.DestroyMaterialAsset(*handle);

			if (!result.IsSuccess())
			{
				DBG("Runtime material destruction: %s", result.message.c_str());
			}
		}
	}
};

void ComponentMaterialState::Register(AssetManager& assets, const rendering::ShaderMaterialDesc& desc)
{
	auto registration = std::make_shared<Registration>(assets, std::nullopt);
	const auto result = assets.RegisterMaterialAsset(desc);
	registration->handle = result.GetHandle<MaterialAssetHandle>();

	if (!registration->handle)
	{
		if (result.result.failureKind != rendering::FailureKind::General)
		{
			throw std::runtime_error("Runtime material registration: " + result.result.message);
		}

		DBG("Runtime material registration: %s", result.result.message.c_str());
		return;
	}

	handle = assets.FindAssetContent(*registration->handle)->handle;
	m_registration = std::move(registration);
}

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
	const GeometryInfo& geometry,
	bool screen)
{
	auto renderTemplate = MakeSubmeshRenderTemplate(context, geometry, screen);

	if (context.pRenderAssets)
	{
		renderTemplate.materialDesc.Register(*context.pAssetManager, renderTemplate.shaderMaterial);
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
	const EngineContext* context = scene.GetEngineContext();

	if (!context || !context->pAssetManager)
	{
		return false;
	}

	const auto* entry = context->pAssetManager->GetAssetEntry(guid);

	if (!entry || entry->type != AssetType::Material)
	{
		return false;
	}

	const auto registration = context->pAssetManager->LoadAsset(guid);
	const auto handle = registration.GetHandle<MaterialAssetHandle>();

	if (!handle)
	{
		DBG("MeshMaterialReference: Failed to acquire material asset %s: %s", guid.ToString().c_str(), registration.result.message.c_str());
		return false;
	}

	AssetReferenceValue resolved;
	resolved.guid = guid;
	resolved.expectedType = AssetType::Material;
	resolved.resolved = true;

	m_reference.SetValue(resolved);

	return true;
}

rendering::MaterialHandle MeshMaterialReference::ForDraw(const SceneBase& scene) const
{
	const auto* context = scene.GetEngineContext();

	if (m_reference.IsResolved() && context && context->pAssetManager)
	{
		auto& assets = *context->pAssetManager;
		const auto handle = assets.FindLoadedAsset<MaterialAssetHandle>(m_reference.GetGuid());

		if (const auto* material = handle ? assets.FindAssetContent(*handle) : nullptr)
		{
			return material->handle;
		}
	}

	return {};
}
