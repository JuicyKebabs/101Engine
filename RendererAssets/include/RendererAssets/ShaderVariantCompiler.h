#pragma once

#include "Renderer/ShaderVariants.h"

namespace rendering::assets
{

[[nodiscard]]
ShaderVariantBytecodeProvider MakeShaderVariantCompiler(std::filesystem::path cacheDirectory);

ShaderVariantBytecodeProvider MakePackagedShaderVariantReader(std::filesystem::path directory);

Result BakeShaderVariant(
	const ShaderVariantSources & sources,
	const std::filesystem::path& directory);

}