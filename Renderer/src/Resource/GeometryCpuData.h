#pragma once

#include "Renderer/Geometry.h"
#include "Renderer/Result.h"

#include <vector>

//--------------------------------------------------------------------
// GeometryCpuData
// Structure to hold geometry data in CPU memory for transfer to GPU.
//--------------------------------------------------------------------

namespace rendering::detail
{

struct VertexStreamData
{
	std::uint32_t slot = 0;
	std::uint32_t stride = 0;
	std::vector<std::byte> bytes;
};

struct GeometryCpuData
{
	std::uint32_t vertexCount = 0;
	std::vector<VertexStreamData> streams;
	std::vector<uint32_t> indices;
	PrimitiveTopology topology = PrimitiveTopology::TriangleList;

	// Calculated once while accepting a complete CPU copy. Revision is added by
	// the registry, so Bounds and Revision can never describe different contents.
	Vector3 boundsCenter;
	float boundsRadius = 0;
	bool hasBounds = false;
};

[[nodiscard]]
Result CopyGeometryCpuData(const GeometryDesc& desc, GeometryCpuData& output);

}