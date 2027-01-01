#include "MaterialPreviewState.h"
#include "MaterialEditState.h"
#include "MaterialFileDialog.h"

#include "Renderer/Renderer.h"
#include "RendererAssets/ShaderAnalyzer.h"
#include "RendererAssets/MeshShaderVariants.h"

#include "Engine/Resource/AssetManager.h"
#include "Engine/Core/Path/ExecutablePath.h"
#include "Engine/Core/Path/PathManager.h"
#include "Engine/Resource/MetaFile.h"

#include <filesystem>
#include <stdexcept>
#include <utility>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <variant>

namespace
{

using MaterialFileDialog::ReportError;
using Path = std::filesystem::path;

rendering::Result BuildPreviewShaderDesc(
	const MaterialEditState& editingState,
	const rendering::assets::MeshShaderVariants& meshShaders,
	rendering::MaterialShaderDesc& output,
	rendering::ShaderSource& analysisSource)
{
	const auto* asset = editingState.GetEditingAsset();

	if (!asset)
	{
		return rendering::Result::Failure("Material Preview: No editing asset available.");
	}

	const auto& sourceText = editingState.GetEditingShaderSource();

	if (sourceText.empty())
	{
		return rendering::Result::Failure("Material Preview: No editing shader source available.");
	}

	if (meshShaders.materialIncludes.empty())
	{
		return rendering::Result::Failure("Material Preview: No material shader includes available.");
	}

	// Use the same logical naming conventin as LoadProjectMaterialShader.
	// A new material may not have a shader asset GUID yet.
	Path filename = "PreviewMaterial.hlsl";

	if (asset->shader.IsValid())
	{
		filename = "ProjectMaterial-" + asset->shader.ToString() + ".hlsl";
	}

	Path shaderDirectory;

	try
	{
		shaderDirectory = GetExecutableDirectory() / L"shaders" / L"MeshVariants";
	}
	catch (const std::runtime_error& error)
	{
		return rendering::Result::Failure(
			std::string("Material Preview: Cannot locate the shader directory. ")
			+ error.what());
	}
	
	rendering::ShaderSource shaderSource;
	shaderSource.logicalPath = shaderDirectory / filename;
	shaderSource.text = sourceText;

	// The renderer resolves includes from its virtual source set.
	rendering::MaterialShaderDesc shaderDesc;
	shaderDesc.source.logicalPath = filename;
	shaderDesc.source.text = sourceText;
	shaderDesc.includes = meshShaders.materialIncludes;

	output = std::move(shaderDesc);
	analysisSource = std::move(shaderSource);

	return rendering::Result::Success();
}

using ShaderVariable = rendering::assets::ShaderVariableDeclaration;
using Text = std::string_view;

Text Trim(Text text)
{
	constexpr Text whitespace = " \t\r\n";
	const auto first = text.find_first_not_of(whitespace);

	if (first == Text::npos)
	{
		return {};
	}

	const auto last = text.find_last_not_of(whitespace);
	return text.substr(first, last - first + 1);
}

Text NormalizeMaterialType(Text type)
{
	if (type.starts_with("const "))
	{
		type.remove_prefix(6);
	}

	if (type.ends_with(" const"))
	{
		type.remove_suffix(6);
	}

	if (type.starts_with("row_major ") || type.starts_with("column_major "))
	{
		type.remove_prefix(type.find(' ') + 1);

		if (type != "float4x4")
		{
			return {};
		}
	}

	return type;
}

using MaterialTypeMatcher = bool (*)(const MaterialAssetValue&);

template<class T>
bool HoldsMaterialType(const MaterialAssetValue& value)
{
	return std::holds_alternative<T>(value);
}

// Returns the function that matches the given HLSL type to a MaterialAssetValue type.
MaterialTypeMatcher FindMaterialType(std::string_view type)
{
	type = NormalizeMaterialType(type);

	if (type == "Texture2D" ||
		(type.starts_with("Texture2D<") && type.ends_with(">")))
	{
		return HoldsMaterialType<Guid>;
	}

	struct TypeEntry
	{
		std::string_view hlslType;
		MaterialTypeMatcher matches;
	};

	static constexpr TypeEntry types[] = {
		{ "float",		HoldsMaterialType<float> },
		{ "float2",		HoldsMaterialType<rendering::Vector2> },
		{ "float3",		HoldsMaterialType<rendering::Vector3> },
		{ "float4",		HoldsMaterialType<rendering::Vector4> },

		{ "int",		HoldsMaterialType<std::int32_t> },
		{ "int2",		HoldsMaterialType<std::array<std::int32_t, 2>> },
		{ "int3",		HoldsMaterialType<std::array<std::int32_t, 3>> },
		{ "int4",		HoldsMaterialType<std::array<std::int32_t, 4>> },

		{ "uint",		HoldsMaterialType<std::uint32_t> },
		{ "uint2",		HoldsMaterialType<std::array<std::uint32_t, 2>> },
		{ "uint3",		HoldsMaterialType<std::array<std::uint32_t, 3>> },
		{ "uint4",		HoldsMaterialType<std::array<std::uint32_t, 4>> },

		{ "bool",		HoldsMaterialType<bool> },
		{ "float4x4",	HoldsMaterialType<rendering::Matrix4x4> }
	};

	for (const auto& entry : types)
	{
		if (entry.hlslType == type)
		{
			return entry.matches;
		}
	}

	return nullptr;
}

// Take over the value of a previous parameter
// if it has the same name and type as the new parameter.
bool TryPreserveMaterialParameterValue(
	const std::vector<MaterialAssetParameter>& previousParameters,
	MaterialTypeMatcher matchesType,
	MaterialAssetParameter& parameter)
{
	const auto previous = std::find_if(
		previousParameters.begin(), previousParameters.end(),
		[&](const MaterialAssetParameter& candidate)
		{
			return candidate.name == parameter.name;
		});

	// Check the existance in the previous parameters based on the name.
	if (previous == previousParameters.end())
	{
		return false;
	}

	// Check the type compatibility with the previous parameter.
	if (!matchesType(previous->defaultValue))
	{
		return false;
	}

	// Preserve the previous value if the name and type match.
	parameter.defaultValue = previous->defaultValue;
	return true;
}

template<class T>
bool ParseMaterialNumber(Text text, T& output)
{
	text = Trim(text);

	if (text.empty())
	{
		return false;
	}

	if constexpr (std::is_same_v<T, float>)
	{
		if (text.ends_with('f') || text.ends_with('F'))
		{
			text.remove_suffix(1);
		}
	}
	else if constexpr (std::is_same_v<T, std::uint32_t>)
	{
		if (text.ends_with('u') || text.ends_with('U'))
		{
			text.remove_suffix(1);
		}
	}

	if (text.starts_with('+'))
	{
		text.remove_prefix(1);

		if (text.starts_with('-') || text.starts_with('+'))
		{
			return false;
		}
	}

	if (text.empty())
	{
		return false;
	}

	T value{};
	const auto* first = text.data();
	const auto* last = first + text.size();
	const auto parsed = std::from_chars(first, last, value);

	if (parsed.ec != std::errc() || parsed.ptr != last)
	{
		return false;
	}

	if constexpr (std::is_same_v<T, float>)
	{
		if (!std::isfinite(value))
		{
			return false;
		}
	}

	output = value;
	return true;
}

bool ReadArgumentList(Text expression, Text name, Text& arguments)
{
	expression = Trim(expression);

	if (!expression.starts_with(name))
	{
		return false;
	}

	expression.remove_prefix(name.size());
	expression = Trim(expression);

	if (!expression.starts_with('(') || !expression.ends_with(')'))
	{
		return false;
	}

	arguments = Trim(expression.substr(1, expression.size() - 2));
	return true;
}

template<class T, std::size_t N>
bool ParseMaterialComponents(Text text, std::array<T, N>& output)
{
	std::array<T, N> values{};

	for (std::size_t i = 0; i < N; ++i)
	{
		const auto comma = text.find(',');
		const bool lastComponent = i + 1 == N;

		if (lastComponent != (comma == Text::npos))
		{
			return false;
		}

		if (!ParseMaterialNumber(text.substr(0, comma), values[i]))
		{
			return false;
		}

		if (!lastComponent)
		{
			text.remove_prefix(comma + 1);
		}
	}

	output = values;
	return true;
}

template<class T, std::size_t N>
bool ReadMaterialNumbers(
	Text type,
	Text expression,
	Text arguments,
	std::array<T, N>& values)
{
	values.fill(T{});

	// Use the type-specific fallback only when the initializer is omitted.
	if (expression.empty())
	{
		if constexpr (std::is_same_v<T, float> && (N == 3 || N == 4))
		{
			if (arguments == "Color")
			{
				values.fill(1.0f);
			}
		}

		if constexpr (N == 1)
		{
			if (arguments.starts_with("Range"))
			{
				Text bounds;
				std::array<T, 2> range{};

				if (!ReadArgumentList(arguments, "Range", bounds) ||
					!ParseMaterialComponents(bounds, range))
				{
					return false;
				}

				if (range[0] > range[1])
				{
					return false;
				}

				values[0] = std::clamp(T{}, range[0], range[1]);
			}
		}

		return true;
	}

	Text components;

	if (ReadArgumentList(expression, type, components))
	{
		// A single scalar can initialize every component of a vector.
		if constexpr (N >= 2 && N <= 4)
		{
			T scalar{};

			if (ParseMaterialNumber(components, scalar))
			{
				values.fill(scalar);
				return true;
			}
		}

		return ParseMaterialComponents(components, values);
	}

	if (expression.starts_with('{') && expression.ends_with('}'))
	{
		components = expression.substr(1, expression.size() - 2);
		return ParseMaterialComponents(components, values);
	}

	if constexpr (N == 1)
	{
		return ParseMaterialNumber(expression, values[0]);
	}

	return false;
}

template<class T, std::size_t N>
bool CreateNumericMaterialValue(
	Text type,
	Text expression,
	Text arguments,
	MaterialAssetValue& output)
{
	std::array<T, N> values{};

	if (!ReadMaterialNumbers(type, expression, arguments, values))
	{
		return false;
	}

	if constexpr (N == 1)
	{
		output = values[0];
	}
	else if constexpr (std::is_same_v<T, float> && N == 2)
	{
		output = rendering::Vector2(values[0], values[1]);
	}
	else if constexpr (std::is_same_v<T, float> && N == 3)
	{
		output = rendering::Vector3(values[0], values[1], values[2]);
	}
	else if constexpr (std::is_same_v<T, float> && N == 4)
	{
		output = rendering::Vector4(
			values[0], values[1], values[2], values[3]);
	}
	else if constexpr (std::is_same_v<T, float> && N == 16)
	{
		output = rendering::Matrix4x4(values.data());
	}
	else
	{
		output = values;
	}

	return true;
}

// Create the default value for a given shader variable declaration.
// Set the static default value for the shader variable declaration
// which has no initial value in source code.
rendering::Result CreateInitialMaterialValue(
	const ShaderVariable& variable,
	MaterialAssetValue& output)
{
	const Text type = NormalizeMaterialType(variable.type);
	const Text expression = Trim(variable.defaultValue);

	Text arguments;

	if (variable.materialArguments.has_value())
	{
		arguments = Trim(*variable.materialArguments);
	}

	const auto matchesType = FindMaterialType(variable.type);

	if (!matchesType)
	{
		return rendering::Result::Failure(
			"Material Preview: Unsupported parameter type '" +
			variable.type +
			"' for '" +
			variable.name + "'.");
	}

	auto invalidInitializer = [&]()
		{
			std::string message =
				"Material Preview: Cannot initialize '" +
				variable.name +
				"' (" +
				variable.type +
				").";

			if (!expression.empty())
			{
				message += " Initializer: " + variable.defaultValue;
			}
			else if (!arguments.empty())
			{
				message += " MATERIAL_PARAMETER(" + std::string(arguments) + ")";
			}

			message +=
				"\n" +
				variable.sourcePath.generic_string() +
				"@" +
				std::to_string(variable.sourceOffset);

			return rendering::Result::Failure(std::move(message));
		};

	// Resolve the default texture only when a new texture value is needed.
	if (matchesType == HoldsMaterialType<Guid>)
	{
		if (!expression.empty())
		{
			return invalidInitializer();
		}

		// Read the default white texture with fixed path from the executable directory.
		const auto whiteGuid = MetaFile::TryLoad(PathManager::Resolve("asset/texture/white.png"));

		if (!whiteGuid || !whiteGuid->IsValid())
		{
			return rendering::Result::Failure(
				"Material Preview: Cannot resolve asset/texture/white.png for '" +
				variable.name +
				"'.");
		}

		output = *whiteGuid;
		return rendering::Result::Success();
	}

	if (type == "bool")
	{
		Text value = expression;
		Text inner;

		if (ReadArgumentList(expression, "bool", inner))
		{
			value = inner;
		}

		if (expression.empty() || value == "false" || value == "0")
		{
			output = false;
		}
		else if (value == "true" || value == "1")
		{
			output = true;
		}
		else
		{
			return invalidInitializer();
		}

		return rendering::Result::Success();
	}

	if (type == "float4x4" && expression.empty())
	{
		output = rendering::Matrix4x4::Identity();
		return rendering::Result::Success();
	}

	using NumericReader = bool (*)(
		Text, Text, Text, MaterialAssetValue&);

	struct NumericEntry
	{
		Text hlslType;
		NumericReader read;
	};

	static constexpr NumericEntry readers[] = {
		{ "float",		CreateNumericMaterialValue<float, 1> },
		{ "float2",		CreateNumericMaterialValue<float, 2> },
		{ "float3",		CreateNumericMaterialValue<float, 3> },
		{ "float4",		CreateNumericMaterialValue<float, 4> },

		{ "int",		CreateNumericMaterialValue<std::int32_t, 1> },
		{ "int2",		CreateNumericMaterialValue<std::int32_t, 2> },
		{ "int3",		CreateNumericMaterialValue<std::int32_t, 3> },
		{ "int4",		CreateNumericMaterialValue<std::int32_t, 4> },

		{ "uint",		CreateNumericMaterialValue<std::uint32_t, 1> },
		{ "uint2",		CreateNumericMaterialValue<std::uint32_t, 2> },
		{ "uint3",		CreateNumericMaterialValue<std::uint32_t, 3> },
		{ "uint4",		CreateNumericMaterialValue<std::uint32_t, 4> },

		{ "float4x4",	CreateNumericMaterialValue<float, 16> }
	};

	for (const auto& reader : readers)
	{
		if (reader.hlslType != type)
		{
			continue;
		}

		if (!reader.read(type, expression, arguments, output))
		{
			return invalidInitializer();
		}

		return rendering::Result::Success();
	}

	return invalidInitializer();
}

rendering::Result BuildMaterialParameters(
	const rendering::assets::ShaderAnalysisResult& analysis,
	const std::vector<MaterialAssetParameter>& previousParameters,
	std::vector<MaterialAssetParameter>& output)
{
	if (!analysis.result.IsSuccess())
	{
		return analysis.result;
	}

	std::vector<MaterialAssetParameter> candidate;

	for (const auto& variable : analysis.variables)
	{
		// MATERIAL_PARAMETER() has an empty argument string.
		if (!variable.materialArguments.has_value())
		{
			continue;
		}

		const auto duplicate = std::find_if(
			candidate.begin(), candidate.end(),
			[&](const MaterialAssetParameter& existing)
			{
				return existing.name == variable.name;
			});

		if (duplicate != candidate.end())
		{
			return rendering::Result::Failure(
				"Material Preview: Duplicate parameter name '"
				+ variable.name +
				"'.");
		}

		const auto mathesType = FindMaterialType(variable.type);

		if (!mathesType)
		{
			return rendering::Result::Failure(
				"Material Preview: Unsupported parameter type '" +
				variable.type +
				"' for '" +
				variable.name + "'.");
		}

		MaterialAssetParameter parameter;
		parameter.name = variable.name;

		const bool preserved = TryPreserveMaterialParameterValue(
			previousParameters,
			mathesType,
			parameter);

		if (!preserved)
		{
			auto result = CreateInitialMaterialValue(variable, parameter.defaultValue);
		
			if (!result.IsSuccess())
			{
				return result;
			}

			if (!mathesType(parameter.defaultValue))
			{
				return rendering::Result::Failure(
					"Material Preview: Initial value type mismatch for '" +
					variable.name +
					"' (" +
					variable.type +
					").");
			}
		}

		candidate.push_back(std::move(parameter));
	}

	output = std::move(candidate);
	return rendering::Result::Success();
}

rendering::Result ConvertPreviewParameters(
	const std::vector<MaterialAssetParameter>& parameters,
	AssetManager& assetManager,
	std::vector<rendering::MaterialParameter>& output)
{
	std::vector<rendering::MaterialParameter> converted;
	converted.reserve(parameters.size());

	const auto resolveTexture = [&](const Guid& guid)
		{
			const auto handle = assetManager.LoadAsset(guid).GetHandle<TextureAssetHandle>();
			const auto* texture = handle ? assetManager.FindAssetContent(*handle) : nullptr;

			return texture ? texture->texture : rendering::TextureHandle{};
		};

	for (const auto& parameter : parameters)
	{
		rendering::MaterialParameter runtimeParameter;
		auto result = ConvertMaterialParameter(parameter, resolveTexture, runtimeParameter);

		if (!result.IsSuccess())
		{
			return result;
		}

		converted.push_back(std::move(runtimeParameter));
	}

	output = std::move(converted);
	return rendering::Result::Success();
}

rendering::Result ValidatePreviewIncludes(
	const rendering::ShaderSource& analysisSource,
	const rendering::assets::ShaderAnalysisResult& analysis,
	const rendering::MaterialShaderDesc& shaderDesc)
{
	const auto directory = analysisSource.logicalPath.parent_path();

	for (const auto& included : analysis.includes)
	{
		const auto logicalPath = included.logicalPath.lexically_normal().lexically_relative(directory);

		if (logicalPath.empty() || *logicalPath.begin() == L"..")
		{
			return rendering::Result::Failure("Material Preview: Include is outside the mesh shader directory.");
		}

		const auto found = std::find_if(
			shaderDesc.includes.begin(), shaderDesc.includes.end(),
			[&](const rendering::ShaderSource& source)
			{
				return source.logicalPath.lexically_normal() == logicalPath;
			});

		if (found == shaderDesc.includes.end())
		{
			return rendering::Result::Failure(
				"Material Preview: Include is unavailable to the renderer: "
				+ logicalPath.generic_string());
		}

		if (found->text != included.text)
		{
			return rendering::Result::Failure(
				"Material Preview: Shader include differs from the loaded renderer source: "
				+ logicalPath.generic_string());
		}
	}

	return rendering::Result::Success();
}

}

bool MaterialPreviewState::NeedsShaderUpdate(const rendering::MaterialShaderDesc& shaderDesc) const
{
	return !m_previewShaderHandle.has_value() || (shaderDesc != m_lastShaderDesc);
}

bool MaterialPreviewState::NeedsAssetUpdate(const MaterialAsset& asset) const
{
	return !m_previewMaterialHandle.has_value() || (asset != m_lastAsset);
}

bool MaterialPreviewState::UpdatePreviewMaterial(
	rendering::Renderer& renderer,
	AssetManager& assetManager,
	const rendering::assets::MeshShaderVariants& meshShaders,
	MaterialEditState& editingState)
{
	const HWND owner = GetActiveWindow();
	const auto* editingAsset = editingState.GetEditingAsset();

	if (!editingAsset)
	{
		return false;
	}

	// Work on acopy until the renderer accepts the new material.
	MaterialAsset snapshot = *editingAsset;

	//----------------------------------------------------------------------------------
	// Prepare the editing shader source and its dependencies.
	//----------------------------------------------------------------------------------
	rendering::MaterialShaderDesc shaderDesc;
	rendering::ShaderSource analysisSource;

	auto result = BuildPreviewShaderDesc(
		editingState,
		meshShaders,
		shaderDesc,
		analysisSource);

	if (!result.IsSuccess())
	{
		ReportError(owner, result);
		return false;
	}

	//----------------------------------------------------------------------------------
	// Analyze the source before comparing the shader descriptions.
	//----------------------------------------------------------------------------------
	auto analysis = rendering::assets::AnalyzeShaderSource(analysisSource);

	if (!analysis.result.IsSuccess())
	{
		auto error = analysis.result;

		if (!analysis.diagnostics.empty())
		{
			error.message += "\n" + analysis.diagnostics;
		}

		ReportError(owner, error);
		return false;
	}

	// Validate that the includes used by the renderer match the includes found in the analysis.
	result = ValidatePreviewIncludes(analysisSource, analysis, shaderDesc);

	if (!result.IsSuccess())
	{
		ReportError(owner, result);
		return false;
	}

	//----------------------------------------------------------------------------------
	// Rebuild editable parameters from the current declaratins and editing values.
	//----------------------------------------------------------------------------------
	std::vector<MaterialAssetParameter> renewedParameters;
	result = BuildMaterialParameters(analysis, snapshot.parameters, renewedParameters);

	if (!result.IsSuccess())
	{
		ReportError(owner, result);
		return false;
	}

	snapshot.parameters = std::move(renewedParameters);

	// Compare the asset after applying the renewed parameter declarations.
	const bool shaderChanged = NeedsShaderUpdate(shaderDesc);
	const bool assetChanged = NeedsAssetUpdate(snapshot);

	if (!shaderChanged && !assetChanged)
	{
		// The editing asset may still differ from the cached preview asset.
		if (editingAsset->parameters != snapshot.parameters)
		{
			editingState.OverwriteParameterValues(snapshot.parameters);
		}
		
		return true;
	}

	//----------------------------------------------------------------------------------
	// Resolve asset references before allocatig renderernresources.
	//----------------------------------------------------------------------------------
	rendering::ShaderMaterialDesc materialDesc;
	materialDesc.renderSettings = snapshot.renderSettings;

	result = ConvertPreviewParameters(
		snapshot.parameters,
		assetManager,
		materialDesc.parameters);

	if (!result.IsSuccess())
	{
		ReportError(owner, result);
		return false;
	}

	//----------------------------------------------------------------------------------
	// Register a replacement shader only when its description has changed.
	//----------------------------------------------------------------------------------
	const auto previousShaderHandle = m_previewShaderHandle;
	auto shaderHandle = previousShaderHandle;
	auto materialHandle = m_previewMaterialHandle;

	if (shaderChanged)
	{
		auto registered = renderer.RegisterMaterialShader(shaderDesc);

		if (!registered.result.IsSuccess())
		{
			ReportError(owner, registered.result);
			return false;
		}

		shaderHandle = registered.handle;
	}

	materialDesc.shader = shaderHandle.value();

	//----------------------------------------------------------------------------------
	// Register the initial material or update the existing preview material.
	//----------------------------------------------------------------------------------
	if (!materialHandle)
	{
		auto registered = renderer.RegisterMaterial(materialDesc);
		result = registered.result;

		if (result.IsSuccess())
		{
			materialHandle = registered.handle;
		}
	}
	else
	{
		result = renderer.UpdateMaterial(*materialHandle, materialDesc);
	}

	if (!result.IsSuccess())
	{
		ReportError(owner, result);

		// Release the shader registered by this update attempt.
		if (shaderChanged && shaderHandle != previousShaderHandle)
		{
			const auto cleanup = renderer.DestroyMaterialShader(shaderHandle.value());

			if (!cleanup.IsSuccess())
			{
				ReportError(owner, cleanup);
			}
		}

		return false;
	}

	//----------------------------------------------------------------------------------
	// Commit the editing state and handles now used by the renderer.
	//----------------------------------------------------------------------------------
	if (editingAsset->parameters != snapshot.parameters)
	{
		editingState.OverwriteParameterValues(snapshot.parameters);
	}

	m_previewShaderHandle = shaderHandle;
	m_previewMaterialHandle = materialHandle;
	m_lastShaderDesc = std::move(shaderDesc);
	m_lastAsset = std::move(snapshot);

	//----------------------------------------------------------------------------------
	// Replace the previous shader after the material has switched to the new shader.
	//----------------------------------------------------------------------------------
	if (previousShaderHandle && previousShaderHandle != shaderHandle)
	{
		const auto cleanup = renderer.DestroyMaterialShader(*previousShaderHandle);

		if (!cleanup.IsSuccess())
		{
			ReportError(owner, cleanup);

			// Return true because the preview material is still valid
			// even if the previous shader could not be destroyed.
		}
	}

	return true;
}