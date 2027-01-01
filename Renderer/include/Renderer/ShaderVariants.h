#pragma once

#include "DrawTypes.h"
#include <filesystem>
#include <functional>

namespace rendering
{

struct ShaderSource
{
	std::filesystem::path logicalPath;	// Path inside the supplied source set.
	std::string text;					// Requires UTF-8 encoding.

	bool operator==(const ShaderSource& other) const
	{
		return logicalPath == other.logicalPath && text == other.text;
	}
};

struct ShaderDefine
{
	std::wstring name;
	std::wstring value;
};

struct MaterialShaderDesc
{
	ShaderSource source;
	std::vector<ShaderSource> includes;

	bool operator==(const MaterialShaderDesc& other) const
	{
		return source == other.source && includes == other.includes;
	}
};

struct VertexFactoryDesc
{
	ShaderSource source;
	std::vector<ShaderSource> includes;
	std::vector<VertexInputElement> inputLayout;
};

struct PassShaderStageDesc
{
	ShaderSource source;
	std::wstring entryPoint = L"main";
};

struct PassShaderDesc
{
	std::string name;
	PassShaderStageDesc vertex;
	std::optional<PassShaderStageDesc> pixel;
	std::vector<ShaderSource> includes;
	std::vector<ShaderDefine> defines;
	bool optimize = true;
	std::optional<BlendMode> blend;
	std::optional<DepthMode> depth;
	std::optional<CullMode> cull;
	std::optional<FillMode> fill;
};

struct ShaderVariantSources
{
	MaterialShaderDesc material;
	VertexFactoryDesc vertexFactory;
	PassShaderDesc pass;
};

struct ShaderVariantBytecode
{
	Result result;
	std::vector<std::byte> vertex;
	std::vector<std::byte> pixel;
};

using ShaderVariantBytecodeProvider = std::function<ShaderVariantBytecode(const ShaderVariantSources&)>;

}