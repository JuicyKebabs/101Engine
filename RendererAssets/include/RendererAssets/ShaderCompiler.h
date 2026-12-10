#pragma once

#include "Renderer/Result.h"
#include "Renderer/ShaderVariants.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace rendering::assets
{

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

struct [[nodiscard]] ShaderCompileResult
{
	Result result;
	std::vector<std::byte> bytecode;					// Compiled DXIL bytecode.
	std::string diagnostics;
	std::vector<std::filesystem::path> dependencies;	// Included paths.
	std::string cacheKey;								// Hash key for a cached .bin file.
	bool loadedFromCache = false;
};

// Compose shaders from the pass, material, and vertex factory sources.
ShaderCompositionResult ComposeShader(const ShaderCompositionDesc& desc);

// Compile a shader from the given source and options. Returns the compiled bytecode, diagnostics, and any dependencies.
ShaderCompileResult CompileShader(const ShaderCompileDesc& desc);

// Save the compiled shader bytecode (DXIL)
// to a binary file in the specified directory.
ShaderCompileResult BakePackagedShaderStage(
	const ShaderCompileDesc& desc,
	const std::filesystem::path& directory);

// Load the compiled shader bytecode (DXIL)
// from a binary file in the specified directory.
ShaderCompileResult ReadPackagedShaderStage(
	const ShaderCompileDesc& desc,
	const std::filesystem::path& directory);

}
