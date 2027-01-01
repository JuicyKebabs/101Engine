#pragma once

#include "Engine/Core/Guid/Guid.h"
#include "Engine/Audio/AudioManager.h"
#include "Model.h"
#include "AnimationClip.h"

#include "RendererAssets/AssetFiles.h"

#include <vector>
#include <string>
#include <cstdint>
#include <optional>
#include <memory>

// Contains the datas which constract the model and the revision number.
// A model is consisted of geometries which shape the model,
// and the datas which describe the model's node hierarchy and skinning data.
// This also has the information about texture dependencies of the model,
// which is used to track the texture assets described in the source model file.
struct ModelContent
{
	std::vector<GeometryInfo> placements;
	std::vector<rendering::GeometryHandle> registeredGeometries;
	std::vector<rendering::assets::ModelNode> nodes;
	std::vector<rendering::assets::MeshSkinData> meshSkins;
	std::vector<ModelAnimationMetadata> animation;
	std::vector<std::string> textureDependencies;
	std::vector<Guid> textureAssetDependencies;
	std::uint64_t revision = 0;
};

struct MaterialContent
{
	rendering::MaterialHandle handle;
	Guid shader;
	std::vector<Guid> textures;
	bool runtimeCreated = false;
};

struct MaterialShaderContent
{
	rendering::MaterialShaderHandle handle;
};

struct TextureContent
{
	rendering::TextureHandle texture;
};

struct AudioContent
{
	AudioHandle audio;
};

struct AnimationContent
{
	Guid guid;
	std::unique_ptr<AnimationClip> clip;
	std::uint32_t generation = 0;
};
