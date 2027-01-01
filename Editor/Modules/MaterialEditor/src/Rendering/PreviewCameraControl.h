#pragma once

#include "Engine/Core/Math/Math.h"

#include <numbers>

class PreviewCameraControl
{
public:
	void UpdateCamera(float orbitDeltaX, float orbitDeltaY, float wheelDelta) noexcept;

	Vector3 GetCameraPosition() const noexcept;
	Matrix4x4 CreateLookAtMatrix() const;
	Matrix4x4 CreatePerspectiveMatrix() const;

private:
	Vector3 m_target{ 0.0f, 0.0f, 0.0f };
	Vector3 m_up{ 0.0f, 1.0f, 0.0f };
	float m_fov = std::numbers::pi_v<float> / 5.0f;
	float m_yaw = 0.0f;
	float m_pitch = 0.0f;
	float m_distance = 5.0f;
};
