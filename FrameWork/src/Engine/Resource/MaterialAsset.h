#pragma once

#include "Engine/Core/GUID/Guid.h"
#include "Renderer/DrawTypes.h"
#include "Renderer/ShaderVariants.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

using MaterialAssetValue = std::variant<
	float, rendering::Vector2, rendering::Vector3, rendering::Vector4,
	std::int32_t, std::array<std::int32_t, 2>, std::array<std::int32_t, 3>, std::array<std::int32_t, 4>,
	std::uint32_t, std::array<std::uint32_t, 2>, std::array<std::uint32_t, 3>, std::array<std::uint32_t, 4>,
	bool, rendering::Matrix4x4, Guid>;

struct MaterialAssetParameter
{
	std::string name;
	MaterialAssetValue defaultValue;
};

struct MaterialAsset
{
	Guid shader;										// GUID of the .matshader file.
	rendering::MaterialRenderSettings renderSettings;	// Render pipeline settings for this material.
	std::vector<MaterialAssetParameter> parameters;		// Parameters which are defined in the material shader and can be overridden for this material.
};

rendering::Result LoadMaterialAsset(const std::filesystem::path& path, MaterialAsset& output);
rendering::Result SaveMaterialAsset(const std::filesystem::path& path, const MaterialAsset& asset);

// Share the source identity and include set between asset loading and offline baking.
rendering::Result LoadProjectMaterialShader(
	const std::filesystem::path& assetRoot,
	const std::filesystem::path& relativePath,
	const Guid& guid,
	const std::vector<rendering::ShaderSource>& includes,
	rendering::MaterialShaderDesc& output);