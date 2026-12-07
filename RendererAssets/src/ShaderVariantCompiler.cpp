#include "RendererAssets/ShaderVariantCompiler.h"
#include "RendererAssets/ShaderCompiler.h"

#include <algorithm>
#include <utility>

namespace rendering::assets
{

namespace
{

void AppendIncludes(
	const std::vector<ShaderSource>& input,
	std::vector<ShaderSource>& output)
{
	for (const ShaderSource& source : input)
	{
		const auto sameSource =
			[&source](const ShaderSource& existing)
			{
				return existing.logicalPath == source.logicalPath &&
					   existing.text == source.text;
			};

		if (std::none_of(output.begin(), output.end(), sameSource))
		{
			output.push_back(source);
		}
	}
}

ShaderCompileResult CompileVariantStage(
	const ShaderVariantSources& sources,
	const PassShaderStageDesc& stage,
	const wchar_t* profile,
	const std::filesystem::path& cacheDirectory)
{
	ShaderCompositionDesc composition;
	composition.pass = stage.source;
	composition.material = sources.material.source;
	composition.vertexFactory = sources.vertexFactory.source;
	composition.options.entryPoint = stage.entryPoint;
	composition.options.targetProfile = profile;
	composition.options.defines = sources.pass.defines;
	composition.options.optimize = sources.pass.optimize;
	composition.options.cacheDirectory = cacheDirectory;

	AppendIncludes(sources.material.includes, composition.includes);
	AppendIncludes(sources.vertexFactory.includes, composition.includes);
	AppendIncludes(sources.pass.includes, composition.includes);

	const auto composed = ComposeShader(composition);

	if (!composed.result.IsSuccess())
	{
		ShaderCompileResult failure;
		failure.result = composed.result;
		return failure;
	}

	return CompileShader(composed.compileDesc);
}

Result DescribeCompileFailure(
	const PassShaderDesc& pass,
	const char* stage,
	const ShaderCompileResult& compiled)
{
	std::string message = pass.name.empty() ? "Pass Shader" : pass.name;
	message += " ";
	message += stage;
	message += ": " + compiled.result.message;

	if (!compiled.diagnostics.empty())
	{
		message += "\n" + compiled.diagnostics;
	}

	return {false, std::move(message)};
}

}	// namespace

ShaderVariantBytecodeProvider MakeShaderVariantCompiler(std::filesystem::path cacheDirectory)
{
	return
		[cacheDirectory = std::move(cacheDirectory)](const ShaderVariantSources& sources)
		{
			ShaderVariantBytecode output;

			auto vertex = CompileVariantStage(sources, sources.pass.vertex, L"vs_6_0", cacheDirectory);

			if (!vertex.result.IsSuccess())
			{
				output.result = DescribeCompileFailure(sources.pass, "VS", vertex);
				return output;
			}

			if (sources.pass.pixel)
			{
				auto pixel = CompileVariantStage(sources, sources.pass.pixel.value(), L"ps_6_0", cacheDirectory);
				
				if (!pixel.result.IsSuccess())
				{
					output.result = DescribeCompileFailure(sources.pass, "PS", pixel);
				}

				output.pixel = std::move(pixel.bytecode);
			}

			output.vertex = std::move(vertex.bytecode);
			return output;
		};
}

}
