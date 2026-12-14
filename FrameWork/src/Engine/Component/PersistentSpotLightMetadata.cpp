#include "PersistentComponentMetadata.h"
#include "PersistentMetadataHelpers.h"
#include "SpotLightComponent.h"

#include <cmath>
#include <utility>

namespace
{
	bool IsPositive(float value)
	{
		return std::isfinite(value) && value > 0.0f;
	}

	bool IsNonnegative(float value)
	{
		return std::isfinite(value) && value >= 0.0f;
	}
}

std::unique_ptr<TypeMetadata> PersistentComponentMetadata::SpotLightComponent(std::string stableTypeName)
{
	using Light = ::SpotLightComponent;
	TypeMetadataBuilder<Light> builder(std::move(stableTypeName));

	builder.SetValidator([](const Light& light)
	{
		return light.GetInnerConeAngle() < light.GetOuterConeAngle() &&
			light.GetShadowNearPlane() < light.GetRange();
	});

	PersistentMetadata::AddComponentName(builder);

	InspectorMetadata colorInspector;
	colorInspector.label = "Color";
	colorInspector.presentation = InspectorPresentation::Color;
	builder.Property("color", &Light::m_color).Inspector(colorInspector)
		.Validate([](const Vector3& color)
		{
			return IsNonnegative(color.x) && IsNonnegative(color.y) && IsNonnegative(color.z);
		});

	InspectorMetadata intensityInspector;
	intensityInspector.label = "Intensity";
	builder.Property("intensity", &Light::m_intensity).Inspector(intensityInspector).Validate(IsNonnegative);

	InspectorMetadata rangeInspector;
	rangeInspector.label = "Range";
	builder.Property("range", &Light::m_range).Inspector(rangeInspector).Validate(IsPositive);

	NumericEditorMetadata coneAngleEditor;
	coneAngleEditor.dragSpeed = 0.25f;
	coneAngleEditor.minimum = 0.0;
	coneAngleEditor.maximum = 90.0;

	InspectorMetadata innerConeInspector;
	innerConeInspector.label = "Inner Cone Angle (deg)";
	innerConeInspector.numeric = coneAngleEditor;
	builder.Property("innerConeAngle", &Light::m_innerConeAngle)
		.Inspector(innerConeInspector).Validate(IsNonnegative);

	InspectorMetadata outerConeInspector;
	outerConeInspector.label = "Outer Cone Angle (deg)";
	outerConeInspector.numeric = coneAngleEditor;
	builder.Property("outerConeAngle", &Light::m_outerConeAngle).Inspector(outerConeInspector)
		.Validate([](float angle) { return IsPositive(angle) && angle < 90.0f; });

	InspectorMetadata castShadowInspector;
	castShadowInspector.label = "Cast Shadow";
	builder.Property("castShadow", &Light::m_castShadow).Inspector(castShadowInspector);

	InspectorMetadata shadowNearInspector;
	shadowNearInspector.label = "Shadow Near Plane";
	builder.Property("shadowNearPlane", &Light::m_shadowNearPlane)
		.Inspector(shadowNearInspector).Validate(IsPositive);

	NumericEditorMetadata shadowBiasEditor;
	shadowBiasEditor.dragSpeed = 0.0001f;
	shadowBiasEditor.format = "%.6f";

	InspectorMetadata shadowBiasInspector;
	shadowBiasInspector.label = "Shadow Bias";
	shadowBiasInspector.numeric = shadowBiasEditor;
	builder.Property("shadowBias", &Light::m_shadowBias).Inspector(shadowBiasInspector).Validate(IsNonnegative);

	return PersistentMetadata::Finish(builder);
}
