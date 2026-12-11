#pragma once

#include "Renderer/ResourceHandle.h"
#include "Renderer/Result.h"
#include "imgui.h"

#include <functional>

struct EngineContext;
class Window;

//---------------------------------------------------------------------------------
// EditorContext
// Access to the engine and its subsystem for the editor concrete implementation.
//---------------------------------------------------------------------------------

namespace editor::core
{

struct EditorContext
{
	EngineContext& engine;
	Window& window;

	std::function<bool(rendering::RenderTargetTextureHandle, ImTextureID&)> registerImage;
	std::function<bool(const rendering::Result&)> checkRenderingResult;
};

}