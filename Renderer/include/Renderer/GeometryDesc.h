#pragma once

#include "Renderer/Math.h"

#include <cstdint>
#include <span>
#include <cstddef>
#include <vector>

//------------------------------------------------------------------------
// Geometry description
// Used to register geometry resources via Register() API from user code.
//------------------------------------------------------------------------

namespace rendering
{

enum class PrimitiveTopology
{
	TriangleList,
};

struct MeshVertex
{
	Vector3 position{};
	Vector3 normal{};
	Vector2 uv{};
	Vector3 tangent{};
	Vector4 color{1.0f, 1.0f, 1.0f, 1.0f};
};

inline constexpr std::uint32_t kMaxVertexStreams = 32;
inline constexpr std::uint32_t kMaxVertexStride = 2048;

struct VertexStreamDesc
{
	std::uint32_t slot = 0;
	std::uint32_t stride = 0;
	std::span<const std::byte> bytes;
};

struct GeometryDesc
{
	std::span<const MeshVertex> vertices;
	std::span<const uint32_t> indices;
	PrimitiveTopology topology = PrimitiveTopology::TriangleList;

	// Typed vertices supply slot 0 when present. Raw streams may also supply slot 0.
	std::span<VertexStreamDesc> streams;
};

}
