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

template<class StageOperation>
ShaderCompileResult ProcessVariantStage(
	const ShaderVariantSources& sources,
	const PassShaderStageDesc& stage,
	const wchar_t* profile,
	const StageOperation& operation)
{
	ShaderCompositionDesc composition;
	composition.pass = stage.source;
	composition.material = sources.material.source;
	composition.vertexFactory = sources.vertexFactory.source;
	composition.options.entryPoint = stage.entryPoint;
	composition.options.targetProfile = profile;
	composition.options.defines = sources.pass.defines;
	composition.options.optimize = sources.pass.optimize;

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

	return operation(composed.compileDesc);
}

Result DescribeStageFailure(
	const ShaderVariantSources& sources,
	const char* stage,
	const ShaderCompileResult& compiled)
{
	std::string message = sources.pass.name.empty() ? "Pass Shader" : sources.pass.name;
	message += " ";
	message += stage;
	message += " [material: " + sources.material.source.logicalPath.generic_string();
	message += ", vertex factory: " + sources.vertexFactory.source.logicalPath.generic_string();
	message += "]: " + compiled.result.message;

	if (!compiled.diagnostics.empty())
	{
		message += "\n" + compiled.diagnostics;
	}

	return {false, std::move(message)};
}

template<class StageOperation>
ShaderVariantBytecode ProcessVariant(
	const ShaderVariantSources& sources,
	const StageOperation& operation)
{
	ShaderVariantBytecode output;
	auto vertex = ProcessVariantStage(sources, sources.pass.vertex, L"vs_6_0", operation);

	if (!vertex.result.IsSuccess())
	{
		output.result = DescribeStageFailure(sources, "VS", vertex);
		return output;
	}

	if (sources.pass.pixel)
	{
		auto pixel = ProcessVariantStage(sources, sources.pass.pixel.value(), L"ps_6_0", operation);

		if (!pixel.result.IsSuccess())
		{
			output.result = DescribeStageFailure(sources, "PS", pixel);
			return output;
		}

		output.pixel = std::move(pixel.bytecode);
	}

	output.vertex = std::move(vertex.bytecode);
	return output;
}

}	// namespace

ShaderVariantBytecodeProvider MakeShaderVariantCompiler(std::filesystem::path cacheDirectory)
{
	return
		[cacheDirectory = std::move(cacheDirectory)]
		(const ShaderVariantSources& sources)
		{
			return
				ProcessVariant(
					sources,
					[&](ShaderCompileDesc desc)
					{
						desc.options.cacheDirectory = cacheDirectory;
						return CompileShader(desc);
					});
		};
}

ShaderVariantBytecodeProvider MakePackagedShaderVariantReader(std::filesystem::path directory)
{
	return
		[directory = std::move(directory)]
		(const ShaderVariantSources& sources)
		{
			return
				ProcessVariant(
					sources,
					[&](const ShaderCompileDesc& desc)
					{
						return ReadPackagedShaderStage(desc, directory);
					});
		};
}

Result BakeShaderVariant(
	const ShaderVariantSources& sources,
	const std::filesystem::path& directory)
{
	return ProcessVariant(
		sources,
		[&](const ShaderCompileDesc& desc)
		{
			return BakePackagedShaderStage(desc, directory);
		}).result;
}

}
