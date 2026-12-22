#pragma once

#include "Engine/Resource/MaterialAsset.h"

#include <filesystem>
#include <string>
#include <optional>

//-----------------------------------------------------------------------------------
// MaterialEditState
// Manages the state of the material asset being edited in the Material Editor.
// Just stores the current state. Not resposible for changing the asset file on disk.
//-----------------------------------------------------------------------------------

class MaterialEditState
{
public:
	MaterialEditState() = default;
	~MaterialEditState() = default;

	// State itself is not responsible for file I/O.
	// Save and Open just changes the state.
	void StartNewMaterial(MaterialAsset asset);
	void OpenMaterialAsset(std::filesystem::path path, MaterialAsset asset);
	void MarkSaved(std::filesystem::path path, MaterialAsset snapshot) noexcept;

	const std::filesystem::path& GetAssetPath() const noexcept { return m_materialAssetPass; }
	
	const MaterialAsset* GetEditingAsset() const noexcept
	{
		return m_editingAssetState ? &*m_editingAssetState : nullptr;
	}

	void SetBlendMode(rendering::BlendMode mode);
	void SetDepthMode(rendering::DepthMode mode);
	void SetCullMode(rendering::CullMode mode);
	void SetFillMode(rendering::FillMode mode);
	void SetParameterValue(const std::string& name, const MaterialAssetValue& value);
	void SetShaderAsset(const Guid& shaderAssetId);

	bool IsDirty() const { return m_editingAssetState != m_savedAssetState; }
	bool NeedsCompile() const { return HasAsset() && !m_isApplied; }
	bool HasAsset() const { return m_editingAssetState.has_value(); }

private:
	// Directory where material assets are stored.
	// If this is empty, editor force user to decide where to save the asset file.
	std::filesystem::path m_materialAssetPass;

	// The saved state of the material asset file.
	// Updated when the asset is opened and saved.
	std::optional<MaterialAsset> m_savedAssetState;

	// The current state of the material asset being edited.
	// (For preview and diff comparison)
	std::optional<MaterialAsset> m_editingAssetState;

	bool m_isApplied = false;	// True if the editing state has been applied to the preview material.
};
