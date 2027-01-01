#pragma once

#include "Renderer/DrawTypes.h"
#include "Renderer/ShaderVariants.h"
#include "Engine/Resource/MaterialAsset.h"
#include "Rendering/PreviewCameraControl.h"

#include <optional>

namespace rendering { class Renderer; }
namespace rendering::assets { class MeshShaderVariants; }
class AssetManager;
struct MaterialEditState;

//--------------------------------------------------------------------------------
// MaterialPreviewState
// Manages the state of the material preview in the Material Editor.
// Responsible for creating and updating the preview material used for rendering.
//--------------------------------------------------------------------------------

enum class PreviewMeshType
{
	Quad,
	Sphere,
	Cube,
	// Imported
};

class MaterialPreviewState
{
public:
	PreviewMeshType GetPreviewMeshType() const noexcept { return m_meshType; }
	PreviewCameraControl& GetCameraControl() noexcept { return m_cameraControl; }
	const PreviewCameraControl& GetCameraControl() const noexcept { return m_cameraControl; }

	void SetPreviewMaterialHandle(std::optional<rendering::MaterialHandle> handle) { m_previewMaterialHandle = handle; }
	void SetPreviewMeshType(PreviewMeshType meshType) noexcept { m_meshType = meshType; }

	std::optional<rendering::MaterialHandle> GetPreviewMaterialHandle() const { return m_previewMaterialHandle; }
	
	bool NeedsShaderUpdate(const rendering::MaterialShaderDesc& shaderDesc) const;
	bool NeedsAssetUpdate(const MaterialAsset& asset) const;

	bool UpdatePreviewMaterial(
		rendering::Renderer& renderer,
		AssetManager& assetManager,
		const rendering::assets::MeshShaderVariants& meshShaders,
		MaterialEditState& editingState);

private:
	PreviewMeshType m_meshType = PreviewMeshType::Sphere;
	PreviewCameraControl m_cameraControl;

	// Handle to the material used for rendering the material preview.
	// nullopt when the material asset is not loaded.
	std::optional<rendering::MaterialHandle> m_previewMaterialHandle;

	// Cached information about last updated material shader and asset to avoid unnecessary updates.
	rendering::MaterialShaderDesc m_lastShaderDesc;
	MaterialAsset m_lastAsset;

	// Handle to the material shader used for rendering the material preview.
	std::optional<rendering::MaterialShaderHandle> m_previewShaderHandle;

};
