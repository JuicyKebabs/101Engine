#include "EditorCore/UI/MaterialParameterEditor.h"
#include "EditorCore/UI/AssetPicker.h"
#include "Engine/Resource/AssetManager.h"

#include "imgui.h"

#include <type_traits>

namespace
{

constexpr float DragSpeed = 0.01f;

// --------------------------------------------------
// Floating point
// --------------------------------------------------

bool EditValue(const char* label, float& value)
{
	return ImGui::DragFloat(label, &value, DragSpeed);
}

bool EditValue(const char* label, rendering::Vector2& value)
{
	float components[] = { value.x, value.y };

	if (!ImGui::DragFloat2(label, components, DragSpeed))
	{
		return false;
	}

	value = rendering::Vector2(components[0], components[1]);

	return true;
}

bool EditValue(const char* label, rendering::Vector3& value)
{
	float components[] = { value.x, value.y, value.z };

	if (!ImGui::DragFloat3(label, components, DragSpeed))
	{
		return false;
	}

	value = rendering::Vector3(components[0], components[1], components[2]);

	return true;
}

bool EditValue(const char* label, rendering::Vector4& value)
{
	float components[] = { value.x, value.y, value.z, value.w };

	if (!ImGui::DragFloat4(label, components, DragSpeed))
	{
		return false;
	}

	value = rendering::Vector4(components[0], components[1], components[2], components[3]);

	return true;
}

// --------------------------------------------------
// Integer
// --------------------------------------------------

bool EditValue(const char* label, std::int32_t& value)
{
	return ImGui::InputScalar(label, ImGuiDataType_S32, &value);
}

bool EditValue(const char* label, std::uint32_t& value)
{
	return ImGui::InputScalar(label, ImGuiDataType_U32, &value);
}

// --------------------------------------------------
// Integer Vector
// --------------------------------------------------

template<std::size_t N>
bool EditValue(const char* label, std::array<std::int32_t, N>& value)
{
	return ImGui::InputScalarN(
		label,
		ImGuiDataType_S32,
		value.data(),
		static_cast<int>(N));
}

template<std::size_t N>
bool EditValue(const char* label, std::array<std::uint32_t, N>& value)
{
	return ImGui::InputScalarN(
		label,
		ImGuiDataType_U32,
		value.data(),
		static_cast<int>(N));
}

// --------------------------------------------------
// Boolean
// --------------------------------------------------

bool EditValue(const char* label, bool& value)
{
	return ImGui::Checkbox(label, &value);
}

// --------------------------------------------------
// Matrix
// --------------------------------------------------

bool EditValue(const char* label, rendering::Matrix4x4& value)
{
	bool changed = false;

	ImGui::PushID(label);
	ImGui::BeginGroup();

	for (int row = 0; row < 4; ++row)
	{
		ImGui::PushID(row);

		changed |= ImGui::InputFloat4("##Row", value.m[row]);

		ImGui::PopID();
	}

	ImGui::EndGroup();
	ImGui::PopID();

	return changed;
}

}

namespace editor::ui
{

bool EditMaterialParameter(const char* label, MaterialAssetValue& value, const AssetManager& assetManager)
{
	return std::visit(
		[&](auto& v) -> bool
		{
			using T = std::decay_t<decltype(v)>;

			if constexpr (std::is_same_v<T, Guid>)
			{
				Guid selected;

				if (AssetPicker::Draw(
					label,
					assetManager,
					AssetType::Texture,
					v,
					selected))
				{
					v = selected;
					return true;
				}

				return false;
			}
			else
			{
				return EditValue(label, v);
			}
		},
		value);
}

}