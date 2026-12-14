#pragma once

#include "Math.h"

#include <array>

namespace rendering
{

struct DirectionalLight
{
	std::array<float, 4> lightDirection{ 0, -1, 0, 0 };
	std::array<float, 4> lightColor{ 1, 1, 1, 1 };
	std::array<float, 4> ambient{ 0.15f, 0.15f, 0.15f, 0 };
};

struct PointLight
{
	std::array<float, 4> lightPosition{ 0, 0, 0, 1 };
	std::array<float, 4> lightColor{ 1, 1, 1, 1 };
	std::array<float, 4> attenuation{ 1.0f, 0.09f, 0.032f, 0 }; // constant, linear, quadratic
	bool castShadows = true;
};

struct SpotLight
{
	Vector3 position;
	Vector3 direction{ 0, 0, 1 }; // Unit world-space direction pointing away from the light.
	Vector3 color{ 1, 1, 1 }; // Linear RGB before intensity is applied.
	float intensity = 1.0f;
	float range = 10.0f;
	float innerConeAngleDegrees = 20.0f; // Half angle from the light axis.
	float outerConeAngleDegrees = 35.0f;
	bool castShadows = false;
	float shadowNearPlane = 0.1f;
	float shadowBias = 0.0005f; // Receiver bias in normalized shadow depth.
};

}
