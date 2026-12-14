#include "UI/SpotLightOverlay.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
	Vector4 ToClipSpace(const Vector3& position, const DirectX::XMMATRIX& matrix)
	{
		Vector4 clip;
		DirectX::XMStoreFloat4(&clip, DirectX::XMVector3Transform(DirectX::XMLoadFloat3(&position), matrix));
		return clip;
	}

	std::array<float, 7> ClipDistances(const Vector4& point)
	{
		// Direct3D's homogeneous clip volume, with a positive w for the perspective divide.
		return { point.w - 1e-6f, point.w + point.x, point.w - point.x,
			point.w + point.y, point.w - point.y, point.z, point.w - point.z };
	}

	Vector2 ToViewportUV(const Vector4& point)
	{
		return Vector2(
			std::clamp(0.5f + 0.5f * (point.x / point.w), 0.0f, 1.0f),
			std::clamp(0.5f - 0.5f * (point.y / point.w), 0.0f, 1.0f));
	}

	void AppendClippedSegment(
		std::vector<SpotLightGuideSegment>& guides, const Vector4& start, const Vector4& end, SpotLightGuide guide)
	{
		const auto startDistances = ClipDistances(start);
		const auto endDistances = ClipDistances(end);
		float enter = 0.0f;
		float leave = 1.0f;

		for (size_t plane = 0; plane < startDistances.size(); ++plane)
		{
			const float startDistance = startDistances[plane];
			const float endDistance = endDistances[plane];
			if (!std::isfinite(startDistance) || !std::isfinite(endDistance))
			{
				return;
			}
			if (startDistance < 0.0f && endDistance < 0.0f)
			{
				return;
			}
			if (startDistance < 0.0f)
			{
				enter = std::max(enter, startDistance / (startDistance - endDistance));
			}
			else if (endDistance < 0.0f)
			{
				leave = std::min(leave, startDistance / (startDistance - endDistance));
			}
		}

		if (enter > leave)
		{
			return;
		}

		const Vector4 clippedStart = start.Lerp(end, enter);
		const Vector4 clippedEnd = start.Lerp(end, leave);
		if (clippedStart.w <= 0.0f || clippedEnd.w <= 0.0f)
		{
			return;
		}

		SpotLightGuideSegment segment;
		segment.startUV = ToViewportUV(clippedStart);
		segment.endUV = ToViewportUV(clippedEnd);
		segment.guide = guide;
		guides.push_back(segment);
	}
}

void SpotLightOverlay::AppendIcon(
	const Matrix4x4& viewProjection, const Vector3& position, const Guid& actorGuid, bool selected)
{
	const Vector4 clip = ToClipSpace(position, DirectX::XMLoadFloat4x4(&viewProjection));
	for (float distance : ClipDistances(clip))
	{
		if (!std::isfinite(distance) || distance < 0.0f)
		{
			return;
		}
	}

	SpotLightIcon icon;
	icon.actorGuid = actorGuid;
	icon.viewportUV = ToViewportUV(clip);
	icon.selected = selected;
	icons.push_back(icon);
}

void SpotLightOverlay::AppendGuides(
	const Matrix4x4& lightToClip, float range, float innerAngleDegrees, float outerAngleDegrees)
{
	const DirectX::XMMATRIX matrix = DirectX::XMLoadFloat4x4(&lightToClip);
	const Vector4 apex = ToClipSpace(Vector3::Zero(), matrix);
	const float outerAngle = DegToRad(outerAngleDegrees);
	constexpr int ringSegments = 32;
	constexpr int arcSegments = 16;

	// Irradiance uses radial distance. Both cone rings and the range arcs lie on the same sphere.
	const auto pointAtRange = [&](float angle, float azimuth)
	{
		const float radius = range * std::sin(angle);
		const Vector3 point(radius * std::cos(azimuth), radius * std::sin(azimuth), range * std::cos(angle));
		return ToClipSpace(point, matrix);
	};

	for (float azimuth : { 0.0f, PI_DIV_2 })
	{
		Vector4 start = pointAtRange(-outerAngle, azimuth);
		for (int step = 1; step <= arcSegments; ++step)
		{
			const float fraction = static_cast<float>(step) / arcSegments;
			const Vector4 end = pointAtRange(std::lerp(-outerAngle, outerAngle, fraction), azimuth);
			AppendClippedSegment(guides, start, end, SpotLightGuide::Range);
			start = end;
		}
	}

	const auto appendCone = [&](float angle, SpotLightGuide guide)
	{
		if (angle == 0.0f)
		{
			AppendClippedSegment(guides, apex, pointAtRange(0.0f, 0.0f), guide);
			return;
		}

		const Vector4 first = pointAtRange(angle, 0.0f);
		Vector4 start = first;
		for (int step = 0; step < ringSegments; ++step)
		{
			if (step % (ringSegments / 4) == 0)
			{
				AppendClippedSegment(guides, apex, start, guide);
			}

			const float azimuth = 2.0f * PI * (static_cast<float>(step + 1) / ringSegments);
			const Vector4 end = step + 1 == ringSegments ? first : pointAtRange(angle, azimuth);
			AppendClippedSegment(guides, start, end, guide);
			start = end;
		}
	};

	appendCone(outerAngle, SpotLightGuide::OuterCone);
	appendCone(DegToRad(innerAngleDegrees), SpotLightGuide::InnerCone);
}
