#pragma once

#include "Renderer/Renderer.h"

#include <filesystem>

struct EditorSelectionPassShaders
{
	rendering::PassShaderHandle picking;
	rendering::PassShaderHandle mask;
};

rendering::Result RegisterEditorSelectionPassShaders(
	rendering::Renderer& renderer,
	const std::filesystem::path& editorShaderDirectory,
	const std::filesystem::path& meshShaderDirectory,
	EditorSelectionPassShaders& output);