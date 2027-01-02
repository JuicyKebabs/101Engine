#pragma once
#include "Core/MaterialEditState.h"

#include <functional>
#include <string>
#include <filesystem>

//------------------------------------------------------------
// EditorCallbacks.h
// Callback interfaces for the material editor UI components.
//------------------------------------------------------------

struct MenuBarCallbacks
{
	bool canSave = false;

	// File menu
	std::function<void(ShaderSourceEditMode)> onNewMaterial;
	std::function<void()> onOpenMaterial;
	std::function<void()> onSaveMaterial;
	std::function<void()> onSaveMaterialAs;

	// Shader menu
	std::function<void()> onOpenMaterialShaderSource;
};

struct DetailsPanelCallbacks
{
	// Render settings
	std::function<void(rendering::BlendMode)> onBlendModeChanged;
	std::function<void(rendering::DepthMode)> onDepthModeChanged;
	std::function<void(rendering::CullMode)> onCullModeChanged;
	std::function<void(rendering::FillMode)> onFillModeChanged;

	// Material parameter changes
	std::function<void(std::string, const MaterialAssetValue&)> onParameterChanged;
};

struct ToolBarCallbacks
{
	std::function<void()> onCompileMaterialShader;
};

struct MaterialGraphPanelCallbacks
{
};