#pragma once

#include "Renderer/FrameRenderData.h"
#include "Renderer/Result.h"
#include "Engine/Core/GUID/Guid.h"
#include "Engine/Graphics/LightTypes.h"
#include "Engine/Graphics/RenderTemplateFactory.h"

class Actor;
class Canvas;
class SceneBase;
class MeshRenderer;
class SkinnedMeshRenderer;
class SpriteRenderer;
class UIRenderer;
class RendererComponent;
class SpotLightComponent;
struct CameraInfo;

enum class RenderSpaceFilter
{
	All,
	WorldOnly,
	ScreenOnly
};

struct RenderViewPolicy
{
	RenderSpaceFilter renderSpaceFilter = RenderSpaceFilter::All;
	const Canvas* canvasViewRoot = nullptr;

	// Editor navigation chooses the projection for a Canvas preview. No Canvas
	// meaning crosses the Renderer API; it receives only View/Object values.
	bool canvasPreview = false;
};

// Temporary Engine-side metadata for Editor extraction.
struct ExtractedObjectRecord
{
	std::size_t objectIndex = 0;
	Guid actorGuid;
	bool alphaMask = false;
	rendering::ViewId viewId = 0;
};

class RenderSystem
{
public:
	explicit RenderSystem(SceneBase* scene = nullptr) : m_scene(scene) {}

	void Register(MeshRenderer* renderer);
	void Register(SkinnedMeshRenderer* renderer);
	void Register(SpriteRenderer* renderer);
	void Register(UIRenderer* renderer);
	void Register(SpotLightComponent* light);

	void Unregister(MeshRenderer* renderer);
	void Unregister(SkinnedMeshRenderer* renderer);
	void Unregister(SpriteRenderer* renderer);
	void Unregister(UIRenderer* renderer);
	void Unregister(SpotLightComponent* light);

	void PrepareRegistrationCapacity(std::size_t additionalComponents);
	void PrepareRegistrationCapacity(const RendererComponent& renderer, std::size_t additionalRenderers);
	void PrepareSpotLightRegistrationCapacity(std::size_t additionalLights);
	
	void FlushRegisters();

	// Render extraction: append all registered Components to the given FrameRenderData.
	rendering::Result AppendFrame(
		rendering::FrameRenderData& frame,
		const rendering::ViewOutput& output,
		const CameraInfo* camera,
		const RenderViewPolicy& policy,
		rendering::ViewId sceneViewId,
		rendering::ViewId overlayViewId,
		std::uint32_t width,
		std::uint32_t height,
		const DirectionalLight& light);

	const std::vector<ExtractedObjectRecord>& GetExtractedObjects() const noexcept { return m_records; }

private:
	rendering::LightData CollectLights(const DirectionalLight& light) const;

	SceneBase* m_scene = nullptr;
	std::vector<MeshRenderer*> m_meshRenderers;
	std::vector<SkinnedMeshRenderer*> m_skinnedMeshRenderers;
	std::vector<SpriteRenderer*> m_spriteRenderers;
	std::vector<UIRenderer*> m_uiRenderers;
	std::vector<SpotLightComponent*> m_spotLights;
	std::vector<ExtractedObjectRecord> m_records;
};
