#pragma once
#include "Renderer/Renderer.h"

#include <vector>
#include <string>
#include <memory>
#include <filesystem>

//--------------------------------------------------------------------------------------------
// ShaderAnalyzer.h
// Utility functions for analyzing shader source code and extracting
// information such as declared parameters, resource bindings, and included files etc...
// The analysis is performed with the DXC IntelliSense compiler and the HLSL reflection API.
//--------------------------------------------------------------------------------------------

namespace rendering::assets
{

struct ShaderVariableDeclaration
{
	std::string name;
	std::string type;
	std::string defaultValue;
	std::string semantic;
	uint32_t sourceOffset;
	std::filesystem::path sourcePath;
};

struct ShaderMacroExpansion
{
	std::string name;
	uint32_t sourceOffset;
	std::filesystem::path sourcePath;
};

struct ShaderAnalysisResult
{
	rendering::Result result;

	std::vector<rendering::ShaderSource> includes;
	std::vector<ShaderVariableDeclaration> variables;
	std::vector<ShaderMacroExpansion> macros;

	std::string diagnostics;
};

ShaderAnalysisResult AnalyzeShaderSource(const rendering::ShaderSource& source);

}