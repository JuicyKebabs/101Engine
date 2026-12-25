#include "AssetManager.h"
#include "Engine/Core/Debug/Debug.h"

#include <cmath>
#include <exception>
#include <fstream>
#include <utility>

AssetLoadResult AssetManager::LoadAnimationClipAsset(const Guid& guid)
{
	const auto* entry = GetAssetEntry(guid);
	rendering::Result failure;
	failure.succeeded = false;
	failure.message = "Failed to load animation clip: " + entry->relativePath;
	try
	{
		// Load asset file and deserialize the animation clip.
		const auto path = std::filesystem::path(m_assetRoot) / std::filesystem::u8path(entry->relativePath);
		std::ifstream input(path, std::ios::binary);
		AnimationClip clip = DeserializeAnimationClip(nlohmann::json::parse(input));

		// Validate and normalize the rotation keys in the animation track.
		for (auto& track : clip.tracks)
		{
			for (auto& key : track.rotations)
			{
				auto& q = key.value;
				const double x = q.x;
				const double y = q.y;
				const double z = q.z;
				const double w = q.w;
				const double length = std::sqrt(x * x + y * y + z * z + w * w);

				if (!std::isfinite(length) || length == 0.0)
				{
					DBG("LoadAnimationClip :  Animation clip has an invalid rotation key: %s", entry->relativePath.c_str());
					return {std::move(failure), std::nullopt};
				}

				q.x = static_cast<float>(x / length);
				q.y = static_cast<float>(y / length);
				q.z = static_cast<float>(z / length);
				q.w = static_cast<float>(w / length);
			}
		}

		AnimationContent content;
		content.guid = guid;
		content.clip = std::make_unique<AnimationClip>(std::move(clip));
		return m_animationClips.Register(std::move(content));
	}
	catch (const std::exception& error)
	{
		failure.message += ": ";
		failure.message += error.what();
		return {std::move(failure), std::nullopt};
	}
}
