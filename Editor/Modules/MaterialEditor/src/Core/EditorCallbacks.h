#pragma once
#include "Core/MaterialEditState.h"

#include <functional>
#include <string>
#include <filesystem>

struct MenuBarCallbacks
{
	bool canSave = false;

	// File menu
	std::function<void()> onNewMaterial;
	std::function<void()> onOpenMaterial;
	std::function<void()> onSaveMaterial;
	std::function<void()> onSaveMaterialAs;

	// Shader menu
	std::function<void()> onNewMaterialShader;
	std::function<void()> onOpenMaterialShader;
};

struct DetailsPanelCallbacks
{
	// Shader operations
	std::function<void(Guid)> onShaderChanged;
	std::function<void(std::filesystem::path)> onShaderOpened;

	// Render settings
	std::function<void(rendering::BlendMode)> onBlendModeChanged;
	std::function<void(rendering::DepthMode)> onDepthModeChanged;
	std::function<void(rendering::CullMode)> onCullModeChanged;
	std::function<void(rendering::FillMode)> onFillModeChanged;

	// Material parameter changes
	std::function<void(std::string, const MaterialAssetValue&)> onParameterChanged;
};