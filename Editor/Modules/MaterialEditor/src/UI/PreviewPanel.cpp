#include "PreviewPanel.h"
#include "Core/MaterialPreviewState.h"

#include <algorithm>

PreviewPanel::CameraInput PreviewPanel::Render(ImTextureID image, PreviewMeshType& meshType)
{
	CameraInput input{};
	const ImVec2 initialSize(560.0f, 560.0f);
	ImGui::SetNextWindowSize(initialSize, ImGuiCond_FirstUseEver);

	if (ImGui::Begin("Preview", nullptr, ImGuiWindowFlags_NoScrollWithMouse))
	{
		//-----------------------------------------------------------------
		// Mesh selection combo box.
		//-----------------------------------------------------------------
		// Keep the labels in PreviewMeshType order.
		constexpr const char* meshNames[] = { "Quad", "Sphere", "Cube" };
		int meshIndex = static_cast<int>(meshType);

		if (ImGui::Combo("Mesh", &meshIndex, meshNames, IM_ARRAYSIZE(meshNames)))
		{
			meshType = static_cast<PreviewMeshType>(meshIndex);
		}

		//-----------------------------------------------------------------
		// Preview image.
		//-----------------------------------------------------------------
		const ImVec2 available = ImGui::GetContentRegionAvail();
		const float edge = std::min(available.x, available.y);

		if (image != ImTextureID_Invalid && edge > 0.0f)
		{
			const ImVec2 imageSize(edge, edge);
			ImGui::InvisibleButton("##PreviewImage", imageSize, ImGuiButtonFlags_MouseButtonLeft);
			const ImVec2 imageMin = ImGui::GetItemRectMin();
			const ImVec2 imageMax = ImGui::GetItemRectMax();
			ImGui::GetWindowDrawList()->AddImage(image, imageMin, imageMax);

			if (ImGui::IsWindowFocused())
			{
				const ImGuiIO& io = ImGui::GetIO();
				const bool dragStartedOnImage = ImGui::IsItemActive() && !ImGui::IsItemActivated();

				if (dragStartedOnImage && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f))
				{
					input.orbitDelta = io.MouseDelta;
				}

				if (ImGui::IsItemHovered())
				{
					input.wheelDelta = io.MouseWheel;
				}
			}
		}
	}

	ImGui::End();
	return input;
}
