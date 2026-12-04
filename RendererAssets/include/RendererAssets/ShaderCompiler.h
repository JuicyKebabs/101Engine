#pragma once

#include "Renderer/Result.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace rendering::assets
{

struct ShaderSource
{
	std::filesystem::path logicalPath;	// Path inside the supplied source set.
	std::string text;					// Requires UTF-8 encoding.
};

struct ShaderDefine
{
	std::wstring name;
	std::wstring value;
};

struct ShaderCompileOptions
{
	std::wstring entryPoint = L"main";
	std::wstring targetProfile = L"vs_6_0";
	std::vector<ShaderDefine> defines;
	bool optimize = true;
	std::filesystem::path cacheDirectory;
};

struct ShaderCompileDesc
{
	ShaderSource source;					// The shader source to compile.
	std::vector<ShaderSource> includes;		// Included files in the shader above.
	ShaderCompileOptions options;
};

struct ShaderCompositionDesc
{
	ShaderSource pass;			// Pass shader
	ShaderSource material;		// Material shader
	ShaderSource vertexFactory;	// Vertex Factory

	std::vector<ShaderSource> includes;	// Included files in the shaders above.
	ShaderCompileOptions options;
};

// Result of the shader composition process.
struct ShaderCompositionResult
{
	Result result;
	ShaderCompileDesc compileDesc;
};

struct ShaderCompileResult
{
	Result result;
	std::vector<std::byte> bytecode;					// Compiled DXIL bytecode.
	std::string diagnostics;
	std::vector<std::filesystem::path> dependencies;	// Included paths.
	std::string cacheKey;								// Hash key for a cached .bin file.
	bool loadedFromCache = false;
};

// Compose shaders from the pass, material, and vertex factory sources.
[[nodiscard]] ShaderCompositionResult ComposeShader(const ShaderCompositionDesc& desc);

// Compile a shader from the given source and options. Returns the compiled bytecode, diagnostics, and any dependencies.
[[nodiscard]] ShaderCompileResult CompileShader(const ShaderCompileDesc& desc);

}