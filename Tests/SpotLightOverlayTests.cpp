#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>

#include "Engine/Core/Math/ValueValidation.h"
#include "UI/SpotLightOverlay.h"

namespace
{
	int failures = 0;

	void Check(bool condition, const char* message)
	{
		if (!condition)
		{
			std::cerr << "FAILED: " << message << '\n';
			++failures;
		}
	}

	bool HasEndpoint(const SpotLightOverlay& overlay, SpotLightGuide guide, const Vector2& expected)
	{
		return std::ranges::any_of(overlay.guides, [&](const SpotLightGuideSegment& segment)
		{
			return segment.guide == guide &&
				(segment.startUV.NearEqual(expected, 0.0001f) || segment.endUV.NearEqual(expected, 0.0001f));
		});
	}
}

int main()
{
	const Matrix4x4 perspective = Matrix4x4::CreatePerspectiveFov(PI_DIV_2, 1.0f, 0.5f, 100.0f);
	Guid lightGuid;
	lightGuid.value.Data1 = 42;
	const Vector3 visible(1.0f, 1.0f, 2.0f);
	const Vector3 outside(3.0f, 0.0f, 2.0f);
	const Vector3 behind(0.0f, 0.0f, -1.0f);
	const Vector3 beforeNearPlane(0.0f, 0.0f, 0.25f);
	const Vector3 pastFarPlane(0.0f, 0.0f, 110.0f);
	SpotLightOverlay icons;
	icons.AppendIcon(perspective, visible, lightGuid, true);
	icons.AppendIcon(perspective, outside, lightGuid, false);
	icons.AppendIcon(perspective, behind, lightGuid, false);
	icons.AppendIcon(perspective, beforeNearPlane, lightGuid, false);
	icons.AppendIcon(perspective, pastFarPlane, lightGuid, false);
	Check(icons.icons.size() == 1, "only the origin inside the clip volume has an icon");
	if (!icons.icons.empty())
	{
		const SpotLightIcon& icon = icons.icons.front();
		const Vector2 expectedUV(0.75f, 0.25f);
		Check(icon.viewportUV.NearEqual(expectedUV, 0.0001f), "icon position follows the viewport projection");
		Check(icon.actorGuid == lightGuid && icon.selected, "icon keeps the actor Guid and selection state");
	}

	constexpr float range = 4.0f;
	constexpr float innerAngle = 20.0f;
	constexpr float outerAngle = 40.0f;
	const Vector3 sideViewPosition(0.0f, 0.0f, 10.0f);
	const Matrix4x4 sideView = Matrix4x4::CreateRotationY(PI_DIV_2) *
		Matrix4x4::CreateTranslation(sideViewPosition) * Matrix4x4::CreateOrthographic(20.0f, 20.0f, 0.5f, 100.0f);
	SpotLightOverlay guides;
	guides.AppendGuides(sideView, range, innerAngle, outerAngle);

	const auto ringEndpoint = [range](float angleDegrees)
	{
		const float angle = DegToRad(angleDegrees);
		return Vector2(0.5f + range * std::cos(angle) / 20.0f, 0.5f - range * std::sin(angle) / 20.0f);
	};
	const Vector2 innerEndpoint = ringEndpoint(innerAngle);
	const Vector2 outerEndpoint = ringEndpoint(outerAngle);
	const Vector2 rangeEndpoint = ringEndpoint(0.0f);
	Check(HasEndpoint(guides, SpotLightGuide::InnerCone, innerEndpoint), "inner ring uses the light's angle and radial range");
	Check(HasEndpoint(guides, SpotLightGuide::OuterCone, outerEndpoint), "outer ring uses the light's angle and radial range");
	Check(HasEndpoint(guides, SpotLightGuide::Range, outerEndpoint), "range arc joins the outer ring");
	Check(HasEndpoint(guides, SpotLightGuide::Range, rangeEndpoint), "range arc reaches the full distance on the rotated axis");

	SpotLightOverlay zeroInnerAngle;
	zeroInnerAngle.AppendGuides(sideView, range, 0.0f, outerAngle);
	const auto innerSegments = std::ranges::count_if(zeroInnerAngle.guides, [](const SpotLightGuideSegment& segment)
	{
		return segment.guide == SpotLightGuide::InnerCone;
	});
	Check(innerSegments == 1 && HasEndpoint(zeroInnerAngle, SpotLightGuide::InnerCone, rangeEndpoint),
		"an inner angle of zero displays a single forward axis segment");

	const Vector3 nearPlaneCrossingPosition(0.0f, 0.0f, -0.25f);
	const Matrix4x4 crossingNearPlane = Matrix4x4::CreateTranslation(nearPlaneCrossingPosition) * perspective;
	SpotLightOverlay clipped;
	clipped.AppendGuides(crossingNearPlane, range, innerAngle, outerAngle);
	const Vector2 rightEdge(1.0f, 0.5f);
	const Vector2 onNearPlane(0.5f + 0.75f * std::tan(DegToRad(innerAngle)), 0.5f);
	Check(HasEndpoint(clipped, SpotLightGuide::OuterCone, rightEdge),
		"a cone edge crossing the side plane is clipped at the viewport edge");
	Check(HasEndpoint(clipped, SpotLightGuide::InnerCone, onNearPlane),
		"a cone edge entering the view through the near plane is clipped there");
	Check(std::ranges::all_of(clipped.guides, [](const SpotLightGuideSegment& segment)
	{
		return ValueValidation::UnitCoordinate2(segment.startUV) && ValueValidation::UnitCoordinate2(segment.endUV);
	}), "clipped segment endpoints are finite viewport coordinates");

	const Vector3 entirelyBehindPosition(0.0f, 0.0f, -10.0f);
	const Matrix4x4 entirelyBehind = Matrix4x4::CreateTranslation(entirelyBehindPosition) * perspective;
	SpotLightOverlay invisible;
	invisible.AppendGuides(entirelyBehind, range, innerAngle, outerAngle);
	Check(invisible.guides.empty(), "guides behind the camera are discarded");

	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
