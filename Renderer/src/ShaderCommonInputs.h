#pragma once

#include "Renderer/FrameRenderData.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

//--------------------------------------------------------------------------------------------
// ShaderCommonInputs.h
// Pre-defined shader constant buffer layouts for CPU/GPU reflection and command preparation.
//--------------------------------------------------------------------------------------------

namespace rendering::detail
{

// Shared CPU/HLSL ABI. Reflection and command preparation use these same layouts.
struct ViewConstants
{
	Matrix4x4 view;
	Matrix4x4 projection;
	Vector4 cameraPosition;
	Matrix4x4 shadowViewProjection;
	Vector4 shadowInformation;
};

struct ObjectConstants
{
	Matrix4x4 world;
	Matrix4x4 normalMatrix;
	Vector4 tint;
};

struct DirectionalLightConstants
{
	std::array<float, 4> direction;
	std::array<float, 4> color;
};

struct LightInformationConstants
{
	std::array<float, 4> ambient;
	std::uint32_t spotLightCount = 0;
	std::uint32_t spotShadowCount = 0;
	std::array<std::uint32_t, 2> padding{};
};

struct SpotLightGpuData
{
	Vector3 position;
	float range = 0;
	Vector3 direction;
	float intensity = 0;
	Vector3 color;
	float cosInnerCone = 0;
	float cosOuterCone = 0;
	std::int32_t shadowIndex = -1;
	std::array<float, 2> padding{};
};

// 128-byte stride lets the SRV share the 256-byte-aligned frame upload arena.
struct SpotShadowGpuData
{
	Matrix4x4 viewProjection;
	float receiverBias = 0;
	std::uint32_t textureIndex = 0;
	std::array<float, 2> padding{};
	std::array<Vector4, 3> stridePadding{};
};

static_assert(std::is_standard_layout_v<ViewConstants>);
static_assert(std::is_standard_layout_v<ObjectConstants>);
static_assert(sizeof(ViewConstants) == 224);
static_assert(offsetof(ViewConstants, shadowViewProjection) == 144);
static_assert(offsetof(ViewConstants, shadowInformation) == 208);
static_assert(sizeof(ObjectConstants) == 144);
static_assert(offsetof(ObjectConstants, normalMatrix) == 64);
static_assert(offsetof(ObjectConstants, tint) == 128);
static_assert(sizeof(DirectionalLightConstants) == 32);
static_assert(offsetof(LightInformationConstants, spotLightCount) == 16);
static_assert(offsetof(LightInformationConstants, spotShadowCount) == 20);
static_assert(sizeof(LightInformationConstants) == 32);
static_assert(offsetof(SpotLightGpuData, direction) == 16);
static_assert(offsetof(SpotLightGpuData, color) == 32);
static_assert(offsetof(SpotLightGpuData, cosOuterCone) == 48);
static_assert(offsetof(SpotLightGpuData, shadowIndex) == 52);
static_assert(sizeof(SpotLightGpuData) == 64);
static_assert(offsetof(SpotShadowGpuData, receiverBias) == 64);
static_assert(offsetof(SpotShadowGpuData, textureIndex) == 68);
static_assert(sizeof(SpotShadowGpuData) == 128);

} // namespace rendering::detail
