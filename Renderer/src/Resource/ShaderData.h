#pragma once

#include <d3d12shader.h>
#include <wrl/client.h>

#include <span>
#include <string_view>

#include "Renderer/DrawTypes.h"

#include <vector>

//---------------------------------------------------------------------
// ShaderData.h
// Reflect shader resource and manage the shader content and metadata.
//---------------------------------------------------------------------

namespace rendering::detail
{

// Reserved register for material constants and pass draw constants.
inline constexpr std::uint32_t kMaterialConstantRegister = 5;
inline constexpr std::uint32_t kPassDrawConstantRegister = 6;
inline constexpr std::uint32_t kRendererRegisterSpace = 1;
inline constexpr std::uint32_t kLightInformationRegister = 5;
inline constexpr std::uint32_t kSpotLightsRegister = 0;
inline constexpr std::uint32_t kSpotShadowsRegister = 1;
inline constexpr std::uint32_t kSpotShadowMapsRegister = 2;
inline constexpr std::uint32_t kShadowMapRegister = 3;
inline constexpr std::uint32_t kShadowSamplerRegister = 0;

inline bool IsSampledTexture(ShaderResourceKind kind) noexcept
{
	return kind == ShaderResourceKind::Texture2D || kind == ShaderResourceKind::Texture2DArray;
}

// Stores the compiled shader bytecode and metadata for a shader resource.
struct ShaderContent
{
	std::uint64_t revision = 1;			// Incremented on each update to the shader content.
	std::vector<std::byte> bytecode;	// Compiled shader bytecode.
	ShaderMetadata metadata;			// Metadata describing the shader's resources, constants, and inputs.
};

HRESULT CreateShaderReflection(
	std::span<const std::byte> bytecode,
	Microsoft::WRL::ComPtr<ID3D12ShaderReflection>& reflection);

// Construct ShaderContent by reflecting the given shader bytecode and populating the metadata.
Result ReflectShader(const ShaderDesc& desc, ShaderContent& output);

// Create the single metadata for pipleine resource by merging the vertex and pixel shader metadata.
// Combines the duplicated constant buffers and resources.
Result MergeMetadata(const ShaderMetadata& vertex, const ShaderMetadata* pixel, ShaderMetadata& output);

// Validate the given material description.
Result ValidateMaterial(const MaterialDesc& desc);

Result ValidateMaterialParameters(std::span<const MaterialParameter> parameters);
Result ValidatePassDrawParameters(std::span<const MaterialParameter> parameters);

const MaterialParameter* FindParameter(
	std::span<const MaterialParameter> parameters,
	std::string_view name) noexcept;

// Convert the abstract type of the material value to the concrete ValueType enum.
ValueType TypeOf(const MaterialValue& value) noexcept;

// Pack resolved draw values at the byte offsets from shader reflection.
Result PackDrawConstants(
	const ShaderConstantBuffer& layout,
	std::span<const MaterialParameter> parameters,
	std::vector<std::byte>& output);

} // namespace rendering::detail
