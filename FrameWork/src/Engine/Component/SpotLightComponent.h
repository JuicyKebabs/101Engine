#pragma once

#include "Component.h"
#include "Engine/Core/Math/Math.h"

class SpotLightComponent final : public Component
{
public:

	Vector3 GetColor() const { return m_color; }
	float GetIntensity() const { return m_intensity; }
	float GetRange() const { return m_range; }
	float GetInnerConeAngle() const { return m_innerConeAngle; }
	float GetOuterConeAngle() const { return m_outerConeAngle; }
	bool GetCastShadow() const { return m_castShadow; }
	float GetShadowNearPlane() const { return m_shadowNearPlane; }
	float GetShadowBias() const { return m_shadowBias; }

private:

	friend class PersistentComponentMetadata;

	void OnAttachOverride() override;
	void OnDetachOverride() override;
	void OnStartOverride() override {}
	void PreUpdateOverride(float) override {}
	void UpdateOverride(float) override {}
	void LateUpdateOverride(float) override {}
	void OnDestroyOverride() override {}

	Vector3 m_color{ 1.0f, 1.0f, 1.0f }; // Linear RGB.
	float m_intensity = 1.0f;
	float m_range = 10.0f;
	float m_innerConeAngle = 20.0f; // Degrees from the light axis.
	float m_outerConeAngle = 35.0f;
	bool m_castShadow = false;
	float m_shadowNearPlane = 0.1f;
	float m_shadowBias = 0.0005f; // Receiver bias in normalized shadow depth.
};
