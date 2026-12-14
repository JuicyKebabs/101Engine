#pragma once

#include <vector>

#include "Engine/Core/Guid/Guid.h"
#include "Engine/Core/Math/Math.h"

enum class SpotLightGuide
{
	Range,
	OuterCone,
	InnerCone
};

struct SpotLightIcon
{
	Guid actorGuid;
	Vector2 viewportUV;
	bool selected = false;
};

struct SpotLightGuideSegment
{
	Vector2 startUV;
	Vector2 endUV;
	SpotLightGuide guide = SpotLightGuide::Range;
};

struct SpotLightOverlay
{
	std::vector<SpotLightIcon> icons;
	std::vector<SpotLightGuideSegment> guides;

	void AppendIcon(const Matrix4x4& viewProjection, const Vector3& position, const Guid& actorGuid, bool selected);
	void AppendGuides(const Matrix4x4& lightToClip, float range, float innerAngleDegrees, float outerAngleDegrees);
};
