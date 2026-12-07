#include "RenderTemplateFactory.h"

#include "Engine/Core/Context/Context.h"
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