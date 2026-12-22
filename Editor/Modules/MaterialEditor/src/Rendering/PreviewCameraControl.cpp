#include "PreviewCameraControl.h"

#include <algorithm>
#include <cmath>

namespace
{

constexpr float OrbitRadiansPerPixel = 0.008f;
constexpr float ZoomSpeed = 0.18f;
constexpr float MaxPitch = 85.0f * std::numbers::pi_v<float> / 180.0f;
constexpr float MinDistance = 1.05f;
constexpr float MaxDistance = 8.5f;

}

void PreviewCameraControl::UpdateCamera(float orbitDeltaX, float orbitDeltaY, float wheelDelta) noexcept
{
	m_yaw = std::remainder(m_yaw - orbitDeltaX * OrbitRadiansPerPixel, 2.0f * std::numbers::pi_v<float>);
	m_pitch = std::clamp(m_pitch + orbitDeltaY * OrbitRadiansPerPixel, -MaxPitch, MaxPitch);
	m_distance = std::clamp(m_distance * std::exp(-wheelDelta * ZoomSpeed), MinDistance, MaxDistance);
}

Vector3 PreviewCameraControl::GetCameraPosition() const noexcept
{
	const float horizontalRadius = m_distance * std::cos(m_pitch);
	const Vector3 offset(
		horizontalRadius * std::sin(m_yaw),
		m_distance * std::sin(m_pitch),
		-horizontalRadius * std::cos(m_yaw));

	return m_target + offset;
}

Matrix4x4 PreviewCameraControl::CreateLookAtMatrix() const
{
	return Matrix4x4::CreateLookAt(GetCameraPosition(), m_target, m_up);
}

Matrix4x4 PreviewCameraControl::CreatePerspectiveMatrix() const
{
	return Matrix4x4::CreatePerspectiveFov(m_fov, 1.0f, 0.1f, 10.0f);
}
