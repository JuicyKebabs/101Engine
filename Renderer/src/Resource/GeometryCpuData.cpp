#include "GeometryCpuData.h"

#include <cmath>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <stdexcept>

namespace rendering::detail
{

namespace
{

// A conservative sphere around the local-space AABB also encloses every
// indexed/unindexed vertex. Use double intermediates to avoid float addition
// overflow when individually finite positions are close to FLT_MAX.
Result CalculateBounds(std::span<const MeshVertex> vertices, GeometryCpuData& data)
{
	//---------------------------------------------------------------
	// 1. Calculate min and max values for each axis.
	//---------------------------------------------------------------
	std::array<double, 3> minimum;
	std::array<double, 3> maximum;
	minimum.fill((std::numeric_limits<double>::max)());
	maximum.fill((std::numeric_limits<double>::lowest)());

	for (const MeshVertex& vertex : vertices)
	{
		const std::array<double, 3> position{ vertex.position.x, vertex.position.y, vertex.position.z };

		for (std::size_t axis = 0; axis < position.size(); ++axis)
		{
			minimum[axis] = (std::min)(minimum[axis], position[axis]);
			maximum[axis] = (std::max)(maximum[axis], position[axis]);
		}
	}

	//---------------------------------------------------------------
	// 2. Calculate the center of the bounding sphere.
	//---------------------------------------------------------------
	Vector3 center;
	center.x = static_cast<float>((minimum[0] + maximum[0]) * 0.5);
	center.y = static_cast<float>((minimum[1] + maximum[1]) * 0.5);
	center.z = static_cast<float>((minimum[2] + maximum[2]) * 0.5);

	//---------------------------------------------------------------
	// 3. Calculate the radius of the bounding sphere.
	//---------------------------------------------------------------
	double radius = 0;

	for (const MeshVertex& vertex : vertices)
	{
		const double horizontal = static_cast<double>(vertex.position.x) - center.x;
		const double vertical = static_cast<double>(vertex.position.y) - center.y;
		const double depth = static_cast<double>(vertex.position.z) - center.z;

		// hypot calculates sqrt(x^2 + y^2 + z^2) without intermediate overflow.
		const double distance = std::hypot(horizontal, vertical, depth);
		radius = (std::max)(radius, distance);
	}

	//---------------------------------------------------------------
	// 4. Round the radius to the next representable float value.
	//---------------------------------------------------------------
	float roundedRadius = static_cast<float>(radius);

	if (static_cast<double>(roundedRadius) < radius)
	{
		// Avoid the case where the next representable float is smaller than the original radius due to rounding errors.
		// std::nextafter increments the float to the next representable value towards positive infinity.
		roundedRadius = std::nextafter(roundedRadius, (std::numeric_limits<float>::infinity)());
	}

	if (!std::isfinite(roundedRadius))
	{
		Result failure;
		failure.succeeded = false;
		failure.message = "Geometry local Bounds cannot be represented by a finite float sphere.";
		return failure;
	}

	data.boundsCenter = center;
	data.boundsRadius = roundedRadius;
	data.hasBounds = true;

	return {};
}

Result ValidateGeometryDesc(const GeometryDesc& desc, std::size_t& vertexCount)
{
	if (desc.topology != PrimitiveTopology::TriangleList)
	{
		return { false, "Unsupported primitive topology." };
	}

	// One 32-bit-sized view per vertex / index buffer.
	constexpr std::size_t maxBufferBytes = (std::numeric_limits<std::uint32_t>::max)();

	if (desc.vertices.size() > maxBufferBytes / sizeof(MeshVertex))
	{
		return { false, "Vertex array is too large." };
	}

	if (desc.indices.size() > maxBufferBytes / sizeof(uint32_t))
	{
		return { false, "Index array is too large." };
	}

	// Validate the vertex streams for slot uniqueness, stride, and size.
	vertexCount = desc.vertices.size();
	std::array<bool, kMaxVertexStreams> occupied{};
	occupied[0] = !desc.vertices.empty();

	for (const VertexStreamDesc& stream : desc.streams)
	{
		if (stream.slot >= occupied.size() || occupied[stream.slot])
		{
			return { false, "Geometry vertex stream slot is out of range or duplicated." };
		}

		const bool validStride = stream.stride > 0 && stream.stride <= kMaxVertexStride;

		if (!validStride || stream.bytes.empty() || stream.bytes.size() > maxBufferBytes)
		{
			return { false, "Geometry vertex stream has an invalid size or stride." };
		}

		const std::size_t streamCount = stream.bytes.size() / stream.stride;

		if (stream.bytes.size() % stream.stride != 0 || (vertexCount != 0 && vertexCount != streamCount))
		{
			return { false, "Geometry vertex stream size is not a multiple of its stride or does not match the vertex count." };
		}

		occupied[stream.slot] = true;
		vertexCount = streamCount;
	}

	if (vertexCount == 0)
	{
		return { false, "Geometry must have at least one vertex." };
	}

	// Validate that all vertex attributes are finite and that indices are within range.
	for (const auto& vertex : desc.vertices)
	{
		const float values[]{
			vertex.position.x, vertex.position.y, vertex.position.z,
			vertex.normal.x, vertex.normal.y, vertex.normal.z,
			vertex.uv.x, vertex.uv.y,
			vertex.tangent.x, vertex.tangent.y, vertex.tangent.z,
			vertex.color.x, vertex.color.y, vertex.color.z, vertex.color.w
		};

		for (const float value : values)
		{
			if (!std::isfinite(value))
			{
				return { false, "Geometry has a non-finite vertex attribute." };
			}
		}
	}

	for (const std::uint32_t index : desc.indices)
	{
		if (index >= vertexCount)
		{
			return { false, "Geometry index is out of range." };
		}
	}

	return {};
}

}

Result CopyGeometryCpuData(const GeometryDesc& desc, GeometryCpuData& output)
{
	std::size_t vertexCount = 0;
	Result validation = ValidateGeometryDesc(desc, vertexCount);

	if (!validation.IsSuccess())
	{
		return validation;
	}

	try
	{
		GeometryCpuData copied;
		copied.topology = desc.topology;
		copied.vertexCount = static_cast<std::uint32_t>(vertexCount);

		if (!desc.indices.empty())
		{
			copied.indices.assign(desc.indices.begin(), desc.indices.end());
		}

		// Total streams is the number of typed vertices plus any additional raw streams.
		copied.streams.reserve(desc.streams.size() + (desc.vertices.empty() ? 0 : 1));

		// Add the basic vertices as a stream if present.
		// This stream is always slot 0 and has a stride of sizeof(MeshVertex).
		if (!desc.vertices.empty())
		{
			const auto bytes = std::as_bytes(desc.vertices);

			VertexStreamData stream;
			stream.stride = sizeof(MeshVertex);
			stream.bytes.assign(bytes.begin(), bytes.end());
			copied.streams.push_back(std::move(stream));

			Result bounds = CalculateBounds(desc.vertices, copied);

			if (!bounds.IsSuccess())
			{
				return bounds;
			}
		}

		// Add the additional vertex streams if present.
		for (const VertexStreamDesc& source : desc.streams)
		{
			VertexStreamData stream;
			stream.slot = source.slot;
			stream.stride = source.stride;
			stream.bytes.assign(source.bytes.begin(), source.bytes.end());
			copied.streams.push_back(std::move(stream));
		}

		// Commit only after the full CPU copy and optional bounds are valid.
		output = std::move(copied);

		return {};
	}
	catch (const std::bad_alloc&)
	{
		return { false, "Geometry CPU allocation failed." };
	}
	catch (const std::length_error&)
	{
		return { false, "Geometry CPU array size is unsupported." };
	}
}

}
