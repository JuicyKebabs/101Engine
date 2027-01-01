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

	bool operator==(const MaterialAssetParameter& other) const;
};

// Helper function to convert a MaterialAssetParameter to a rendering::MaterialParameter.
// Both parameter definition cannot be integrated into a single structure
// because the way to reference texture is different between the asset and the runtime.
// The asset uses a GUID to reference the texture, while the runtime uses a TextureHandle.
// So the template function TextureResolver is required to resolve the GUID to a TextureHandle.
template<class TextureResolver>
rendering::Result ConvertMaterialParameter(
	const MaterialAssetParameter& source,
	TextureResolver&& resolveTexture,
	rendering::MaterialParameter& output)
{
	rendering::MaterialParameter candidate;
	candidate.name = source.name;

	// Resolve the asset default value to a runtime value.
	const auto result = std::visit(
		[&](const auto& value) -> rendering::Result
		{
			// Get the type of the value in the variant.
			using Value = std::decay_t<decltype(value)>;

			if constexpr (std::is_same_v<Value, Guid>)
			{// Resolve the texture handle with the provided resolver function.
				const rendering::TextureHandle handle = resolveTexture(value);

				if (handle == rendering::TextureHandle{})
				{
					return {
						false,
						"Material parameter '" + source.name +
							"': failed to resolve texture " + value.ToString()
					};
				}

				candidate.value = handle;
			}
			else
			{// Just assign the value directly to the runtime parameter.
				candidate.value = value;
			}

			return {};
		},
		source.defaultValue);

	if (!result.IsSuccess())
	{
		return result;
	}

	output = std::move(candidate);
	return {};
}

// On memory representation of a material asset.
struct MaterialAsset
{
	Guid shader;										// GUID of the .matshader file.
	rendering::MaterialRenderSettings renderSettings;	// Render pipeline settings for this material.
	std::vector<MaterialAssetParameter> parameters;		// Parameters which are defined in the material shader and can be overridden for this material.

	bool operator==(const MaterialAsset& other) const
	{
		return shader == other.shader &&
			renderSettings == other.renderSettings &&
			parameters == other.parameters;
	}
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
