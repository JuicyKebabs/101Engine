#pragma once

#include "imgui.h"

enum class PreviewMeshType;

class PreviewPanel
{
public:
	struct CameraInput
	{
		ImVec2 orbitDelta{};
		float wheelDelta = 0.0f;
	};

	CameraInput Render(ImTextureID image, PreviewMeshType& meshType);
};
