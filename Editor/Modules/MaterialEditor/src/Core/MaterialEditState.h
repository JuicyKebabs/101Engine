#pragma once

#include "Engine/Resource/MaterialAsset.h"

#include <filesystem>
#include <string>
#include <optional>

class AssetManager;

//-----------------------------------------------------------------------------------
// MaterialEditState
// Manages the state of the material asset being edited in the Material Editor.
// Just stores the current state. Not resposible for changing the asset file on disk.
//-----------------------------------------------------------------------------------

// Compile process is different for HLSL and Graph shader source.
// HLSL mode compiles the shader source code that is saved on disk.
// Graph mode compiles the shader source code that is converted from the graph to HLSL code in memory.
enum class ShaderSourceEditMode
{
	HLSL,
	Graph
};

enum class PreviewUpdateState
{
	Applied,
	Pending,
	Failed
};

class MaterialEditState
{
public:
	MaterialEditState() = default;
	~MaterialEditState() = default;

	// State itself is not responsible for file I/O.
	// Save and Open just changes the state.
	void StartNewMaterial(MaterialAsset asset, std::string shaderSource, ShaderSourceEditMode editMode);
	void OpenMaterialAsset(std::filesystem::path path, MaterialAsset asset);
	void MarkSaved(std::filesystem::path path, MaterialAsset snapshot) noexcept;

	const std::filesystem::path& GetAssetPath() const noexcept { return m_materialAssetPath; }
	
	const MaterialAsset* GetEditingAsset() const noexcept
	{
		return m_editingAssetState ? &*m_editingAssetState : nullptr;
	}

	std::vector<rendering::MaterialParameter> GetMaterialOverrides(AssetManager& assetManager) const;

	void SetBlendMode(rendering::BlendMode mode);
	void SetDepthMode(rendering::DepthMode mode);
	void SetCullMode(rendering::CullMode mode);
	void SetFillMode(rendering::FillMode mode);
	void SetParameterValue(const std::string& name, const MaterialAssetValue& value);
	void OverwriteParameterValues(const std::vector<MaterialAssetParameter>& parameters);
	void SetShaderAsset(const Guid& shaderAssetId);

	ShaderSourceEditMode GetShaderSourceEditMode() const noexcept { return m_shaderSourceEditMode; }
	const std::string& GetEditingShaderSource() const noexcept { return m_editingShaderSource; }
	bool IsDirty() const { return m_editingAssetState != m_savedAssetState; }
	bool HasAsset() const { return m_editingAssetState.has_value(); }
	bool HasSavedAsset() const { return m_savedAssetState.has_value(); }
	bool NeedsPreviewUpdate() const { return m_previewUpdateState == PreviewUpdateState::Pending && HasAsset(); }
	bool IsPreviewUpdateFailed() const { return m_previewUpdateState == PreviewUpdateState::Failed; }
	bool IsShaderSourceUnsaved() const { return m_editingShaderSource != m_savedShaderSource; }

	void SetEditingShaderSourceEditMode(ShaderSourceEditMode mode) { m_shaderSourceEditMode = mode; }
	void SetEditingShaderSource(std::string source) { m_editingShaderSource = std::move(source); }
	void MarkPreviewUpdated() { m_previewUpdateState = PreviewUpdateState::Applied; }
	void MarkPreviewUpdatePending() { m_previewUpdateState = PreviewUpdateState::Pending; }
	void MarkPreviewUpdateFailed() { m_previewUpdateState = PreviewUpdateState::Failed; }

private:
	ShaderSourceEditMode m_shaderSourceEditMode = ShaderSourceEditMode::HLSL;
	PreviewUpdateState m_previewUpdateState = PreviewUpdateState::Pending;

	// Directory where material assets are stored.
	// If this is empty, editor force user to decide where to save the asset file.
	std::filesystem::path m_materialAssetPath;

	// The saved state of the material asset file.
	// Updated when the asset is opened and saved.
	// nullopy when the asset is new and not yet saved to disk.
	std::optional<MaterialAsset> m_savedAssetState;

	// The current state of the material asset being edited.
	// (For preview and diff comparison)
	std::optional<MaterialAsset> m_editingAssetState;

	// The shader source code being edited in the editor.
	// "Compile" commands compiles this shader source code and updates the preview material.
	// (Not update the saved shader source)
	std::string m_editingShaderSource;

	// The shader source code that was last saved to disk.
	// Used to determine if the shader source has unsaved changes.
	std::string m_savedShaderSource;
};
