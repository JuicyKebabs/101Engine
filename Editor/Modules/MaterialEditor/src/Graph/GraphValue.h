#pragma once

#include "Engine/Core/Math/Math.h"

#include <variant>

namespace graph
{

enum class ValueType
{
	Float,
	Float2,
	Float3,
	Float4
};

using Value = std::variant<
	float,
	Vector2,
	Vector3,
	Vector4>;

}