#pragma once

#include <variant>
#include <cstdint>
#include <limits>

//---------------------------------------------------------------------------------
// AssetHandleTemplate class and specific asset handle type aliases
// Template class to represent a handle for various asset types
// and type aliases for specific asset handles.
//---------------------------------------------------------------------------------

// Unified expression of an asset identity.
template <class Tag>
struct AssetHandleTemplate
{
	static constexpr std::uint32_t InvalidIndex = (std::numeric_limits<uint32_t>::max)();

	uint32_t slotIndex = InvalidIndex;	// The index indicating the location in the resource array for given resource type.
	uint32_t generation = InvalidIndex;	// The number of reusing times for the slot index when this handle is created, used to detect stale handles.

	constexpr bool operator==(const AssetHandleTemplate& other) const noexcept = default;
};

// Type aliases for specific resource handles.
namespace asset::tag
{

struct ModelAssetTag;
struct TextureAssetTag;
struct MaterialAssetTag;
struct MaterialShaderAssetTag;
struct AudioAssetTag;
struct AnimationClipAssetTag;

}

// Aliases for specific asset handles.
using ModelAssetHandle = AssetHandleTemplate<asset::tag::ModelAssetTag>;
using TextureAssetHandle = AssetHandleTemplate<asset::tag::TextureAssetTag>;
using MaterialAssetHandle = AssetHandleTemplate<asset::tag::MaterialAssetTag>;
using MaterialShaderAssetHandle = AssetHandleTemplate<asset::tag::MaterialShaderAssetTag>;
using AudioAssetHandle = AssetHandleTemplate<asset::tag::AudioAssetTag>;
using AnimationClipAssetHandle = AssetHandleTemplate<asset::tag::AnimationClipAssetTag>;

// Size validation.
static constexpr std::size_t AssetHandleSize = sizeof(std::uint32_t) * 2;
static_assert(sizeof(ModelAssetHandle) == AssetHandleSize);
static_assert(sizeof(TextureAssetHandle) == AssetHandleSize);
static_assert(sizeof(MaterialAssetHandle) == AssetHandleSize);
static_assert(sizeof(MaterialShaderAssetHandle) == AssetHandleSize);
static_assert(sizeof(AudioAssetHandle) == AssetHandleSize);
static_assert(sizeof(AnimationClipAssetHandle) == AssetHandleSize);

// Unified expression of an asset handle that can represent any asset type.
using AssetHandle = std::variant<
	ModelAssetHandle,
	TextureAssetHandle,
	MaterialAssetHandle,
	MaterialShaderAssetHandle,
	AudioAssetHandle,
	AnimationClipAssetHandle
>;

