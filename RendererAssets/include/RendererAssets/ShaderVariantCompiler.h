#pragma once

#include "Renderer/ShaderVariants.h"

namespace rendering::assets
{

[[nodiscard]]
ShaderVariantBytecodeProvider MakeShaderVariantCompiler(const std::filesystem::path cacheDirectory);

}