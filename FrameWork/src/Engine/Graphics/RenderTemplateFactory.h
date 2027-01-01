#pragma once

#include "Engine/Graphics/RenderData.h"
#include "Engine/Resource/AssetReference.h"
#include "Engine/Resource/MeshHandle.h"
#include "Engine/Resource/Texture.h"
#include "Renderer/DrawTypes.h"

#include <vector>
#include <memory>

class SceneBase;
class Actor;
class AssetManager;
struct EngineContext;
struct GeometryInfo;

// Each component owns its CPU draw template and bounds snapshot.
struct MeshDesc
{
	MeshHandle meshHandle;
	std::uint32_t startIndex = 0;
	std::int32_t baseVertex = 0;
	Vector3 boundsCenter;
	float boundsRadius = 0;
	std::uint64_t boundsRevision = 0;
};

// The automatic Material has fixed shader/blend intent. Its owned description
// lets a Component update its own UV/pivot/flip without editing a shared value.
struct ComponentMaterialState
{
	void Register(AssetManager& assets, const rendering::ShaderMaterialDesc& desc);

	TextureHandle textureHandle;
	rendering::MaterialHandle handle;
	rendering::ShaderMaterialDesc description;
	bool screen = false;

private:
	struct Registration;
	// Copies of a template retain its material until the last copy is released.
	std::shared_ptr<Registration> m_registration;
};

struct SubmeshRenderTemplate
{
	MeshDesc meshDesc;
	ComponentMaterialState materialDesc;
	rendering::ShaderMaterialDesc shaderMaterial;
	Matrix4x4 localToModel = Matrix4x4::Identity();
};

// Manages the optional Material reference for a MeshRenderer and SkinnedMeshRenderer.
// An optional asset applied to every submesh. AssetManager owns its Material.
class MeshMaterialReference
{
public:
	const AssetReference<MaterialAsset>& Get() const { return m_reference; }
	bool TrySet(Actor* owner, const AssetReference<MaterialAsset>& reference);
	bool Resolve(Actor* owner, SceneBase& scene);
	rendering::MaterialHandle ForDraw(const SceneBase& scene) const;

private:
	bool Acquire(SceneBase& scene, const Guid& guid);

	AssetReference<MaterialAsset> m_reference;
};

using MeshRenderTemplate = std::vector<SubmeshRenderTemplate>;

SubmeshRenderTemplate MakeSubmeshRenderTemplate(
	const EngineContext& context,
	const GeometryInfo& geometry,
	bool screen);

SubmeshRenderTemplate PrepareSubmeshRenderTemplate(
	const EngineContext& engineContext,
	const GeometryInfo& geometryInfo,
	bool screen);

struct SpriteRenderTemplate
{
	ComponentMaterialState materialDesc;
	BillboardType billboardType = BillboardType::None;
};

struct UIRenderElement
{
	ComponentMaterialState materialDesc;
};

using UIRenderTemplate = std::vector<UIRenderElement>;
