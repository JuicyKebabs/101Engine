#pragma once

#include "RendererAssets/AssetFiles.h"

#include <string>
#include <vector>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

// One entry per model placement; repeated nodes may share GeometryHandle.
// Bounds/Revision snapshots belong to MeshRenderer, never this catalog cache.
struct GeometryInfo
{
	rendering::GeometryHandle geometry;				// Handle to the geometry resource in renderer.
	rendering::TextureHandle texture;				// Handle to the texture resource in renderer.
	Matrix4x4 localToModel = Matrix4x4::Identity();	// Local transform from the node to the model space.
	std::optional<std::size_t> meshIndex;			// Index of the mesh in the model's mesh array, if applicable.
};

struct SkinnedModelView
{
	std::span<const GeometryInfo> placements;					// View of the geometry placements for the model.
	std::span<const rendering::assets::ModelNode> nodes;		// View of the model's node hierarchy.
	std::span<const rendering::assets::MeshSkinData> meshSkins;	// View of the skinning data for each mesh in the model.
	std::uint64_t revision = 0;									// Incremented when cached geometry is released and re-registered.
};

struct ModelAnimationMetadata
{
	std::string name;											// Name of the animation clip.
	std::vector<rendering::assets::AnimationChannel> channels;	// Animation channels for the clip.
	double duration = 0;										// Duration of the animation clip in seconds.
	double ticksPerSecond = 30;									// Ticks per second for the animation clip.
};
