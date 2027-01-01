#include "RendererAssets/ShaderAnalyzer.h"

#include <windows.h>
#include <objbase.h>
#include <dxcapi.h>
#include <dxcisense.h>
#include <wrl/client.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <optional>
#include <regex>
#include <string_view>
#include <algorithm>

namespace rendering::assets
{

namespace
{

using Microsoft::WRL::ComPtr;
using DxcString = std::unique_ptr<char, decltype(&CoTaskMemFree)>;	// RAII wrapper for DXC strings.
using Path = std::filesystem::path;

ShaderAnalysisResult Failure(const std::string& message, const std::string& diagnostics = "")
{
	ShaderAnalysisResult result;
	result.result = rendering::Result::Failure(message);
	result.diagnostics = diagnostics;
	return result;
}

std::string Utf8(const Path& path)
{
	const auto utf8 = path.generic_u8string();
	return std::string(utf8.begin(), utf8.end());
}

// Collect diagnostics from the translation unit and format them into a string.
rendering::Result CollectDiagnostics(
	IDxcTranslationUnit& translationUnit,
	std::string& output)
{
	unsigned count = 0;

	//---------------------------------------------------------------
	// Retrieve the number of diagnostics from the translation unit.
	//---------------------------------------------------------------
	if (FAILED(translationUnit.GetNumDiagnostics(&count)))
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve diagnostic count.");
	}

	bool hasError = false;

	//---------------------------------------------------------------
	// Iterate through the diagnostics and format them into a string.
	//---------------------------------------------------------------
	for (unsigned i = 0; i < count; ++i)
	{
		//---------------------------------------------------------------
		// Retrieve the diagnostic at the current index.
		//---------------------------------------------------------------
		ComPtr<IDxcDiagnostic> diagnostic;

		HRESULT hr = translationUnit.GetDiagnostic(i, diagnostic.GetAddressOf());

		if (FAILED(hr) || !diagnostic)
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to retrieve diagnostic.");
		}

		//---------------------------------------------------------------
		// Retrieve the severity of the diagnostic.
		//---------------------------------------------------------------
		DxcDiagnosticSeverity severity{};

		if (FAILED(diagnostic->GetSeverity(&severity)))
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to retrieve diagnostic severity.");
		}

		//---------------------------------------------------------------
		// Extract the file name, line number, column number,
		// and message from the diagnostic.
		//---------------------------------------------------------------
		LPSTR rawMessage = nullptr;
		
		// Format the diagnostic message with source location, column, and severity.
		const auto options =
			static_cast<DxcDiagnosticDisplayOptions>(
				DxcDiagnostic_DisplaySourceLocation |
				DxcDiagnostic_DisplayColumn |
				DxcDiagnostic_DisplaySeverity);

		hr = diagnostic->FormatDiagnostic(options, &rawMessage);

		// Wrap the raw message in a RAII wrapper.
		DxcString message(rawMessage, &CoTaskMemFree);

		if (FAILED(hr) || !message)
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to format diagnostic.");
		}

		// Start a new line if the output is already populated.
		if (!output.empty())
		{
			output += '\n';
		}
		output += message.get();

		// Severity error or fatal indicates a shader compilation error.
		if (severity == DxcDiagnostic_Error || severity == DxcDiagnostic_Fatal)
		{
			hasError = true;
		}
	}

	if (hasError)
	{
		return rendering::Result::Failure("Shader Analyzer: Shader source contains errors.");
	}

	return rendering::Result::Success();
}

// Common RAII wrapper for DXC object arrays.
template<typename T>
struct DxcObjectArray
{
	T** data = nullptr;
	unsigned count = 0;

	DxcObjectArray() = default;

	DxcObjectArray(const DxcObjectArray&) = delete;
	DxcObjectArray& operator=(const DxcObjectArray&) = delete;

	~DxcObjectArray()
	{
		if (data)
		{
			for (unsigned i = 0; i < count; ++i)
			{
				if (data[i])
				{
					data[i]->Release();
				}
			}

			CoTaskMemFree(data);
		}
	}
};

// Extract included shader sources from the translation unit.
// This does not support logical includes (e.g., #include "common.h") and only extracts physical file includes.
// Logical includes analysis is installed later...
rendering::Result ExtractIncludes(
	IDxcTranslationUnit& translationUnit,
	const Path& mainPath,
	std::vector<rendering::ShaderSource>& output)
{
	//---------------------------------------------------------------------------------
	// Extract the inclusion list from the translation unit.
	//---------------------------------------------------------------------------------
	DxcObjectArray<IDxcInclusion> inclusions;
	HRESULT hr = translationUnit.GetInclusionList(&inclusions.count, &inclusions.data);

	if (FAILED(hr))
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve inclusion list.");
	}

	//---------------------------------------------------------------------------------
	// Iterate through the inclusion list and extract the included shader sources.
	// Avoid processing the same inclusion multiple times by tracking visited paths.
	//---------------------------------------------------------------------------------
	std::set<Path> visited;
	visited.insert(mainPath.lexically_normal());

	for (unsigned i = 0; i < inclusions.count; ++i)
	{
		ComPtr<IDxcFile> file;

		hr = inclusions.data[i]->GetIncludedFile(file.GetAddressOf());

		if (FAILED(hr) || !file)
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to retrieve included file.");
		}

		LPSTR rawName = nullptr;
		
		hr = file->GetName(&rawName);

		DxcString fileName(rawName, &CoTaskMemFree);

		if (FAILED(hr) || !fileName)
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to retrieve included file name.");
		}

		const auto path = std::filesystem::u8path(fileName.get()).lexically_normal();

		if (!visited.insert(path).second)
		{
			continue; // Skip already visited paths.
		}

		std::ifstream stream(path, std::ios::binary);

		if (!stream)
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to open included file: " + Utf8(path));
		}

		rendering::ShaderSource include;
		include.logicalPath = path;

		include.text = std::string(
			std::istreambuf_iterator<char>(stream),
			std::istreambuf_iterator<char>());

		if (stream.bad())
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to read included file: " + Utf8(path));
		}

		output.push_back(std::move(include));
	}

	return rendering::Result::Success();
}

// Retrieve the source location (file path and offset) of a cursor in the shader source.
rendering::Result GetSourceLocation(
	IDxcCursor& cursor,
	Path& outputPath,
	uint32_t& outputOffset)
{

	//----------------------------------------------------------------
	// Retrieve the source location of the cursor.
	//----------------------------------------------------------------
	ComPtr<IDxcSourceLocation> location;

	HRESULT hr = cursor.GetLocation(location.GetAddressOf());

	if (FAILED(hr) || !location)
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve cursor location.");
	}

	//----------------------------------------------------------------
	// Retrieve the file path and offset of the source location.
	//----------------------------------------------------------------
	ComPtr<IDxcFile> file;
	unsigned offset = 0;

	hr = location->GetSpellingLocation(file.GetAddressOf(), nullptr, nullptr, &offset);

	if (FAILED(hr) || !file)
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve cursor spelling location.");
	}

	//----------------------------------------------------------------
	// Retrieve the file name of the source location.
	//----------------------------------------------------------------
	LPSTR rawName = nullptr;

	hr = file->GetName(&rawName);

	DxcString fileName(rawName, &CoTaskMemFree);

	if (FAILED(hr) || !fileName)
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve cursor file name.");
	}

	// Set the output path and offset to the retrieved values.
	outputPath = std::filesystem::u8path(fileName.get()).lexically_normal();
	outputOffset = offset;

	return rendering::Result::Success();
}

using Text = std::string_view;

// Retrieve the source range (start and end offsets) of a cursor in the shader source.
bool GetRange(IDxcCursor& cursor, Text source, unsigned& start, Text& outputText)
{
	ComPtr<IDxcSourceRange> range;
	unsigned end = 0;

	if (FAILED(cursor.GetExtent(&range)) ||
		!range ||
		FAILED(range->GetOffsets(&start, &end)))
	{
		return false;
	}

	if (start > end || end > source.size())
	{
		return false;
	}

	outputText = source.substr(start, end - start);
	return true;
}

Text SourceText(
	const rendering::ShaderSource& source,
	const ShaderAnalysisResult& result,
	const Path& path)
{
	if (source.logicalPath.lexically_normal() == path)
	{
		return source.text;
	}

	for (const auto& include : result.includes)
	{
		if (include.logicalPath == path)
		{
			return include.text;
		}
	}

	return {};
}

bool IsMaterialValue(Text type)
{
	static constexpr Text types[] = {
		"float", "float2", "float3", "float4",
		"int", "int2", "int3", "int4",
		"uint", "uint2", "uint3", "uint4",
		"bool", "float4x4"
	};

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
		return type == "float4x4";
	}

	return std::find(std::begin(types), std::end(types), type) != std::end(types);
}

bool IsParameterScope(IDxcCursor& cursor, Text source, Text type)
{
	ComPtr<IDxcCursor> parent;
	DxcCursorKind kind{};

	if (FAILED(cursor.GetLexicalParent(&parent)) ||
		!parent ||
		FAILED(parent->GetKind(&kind)))
	{
		return false;
	}

	if (kind == DxcCursor_TranslationUnit)
	{
		unsigned start = 0;
		Text declaration;

		if (!GetRange(cursor, source, start, declaration))
		{
			return false;
		}

		const auto end = source.find(';', start);

		if (end == Text::npos)
		{
			return false;
		}

		declaration = source.substr(start, end - start);
		static const std::regex texture(R"(^Texture2D\s*(<[^>]+>\s*)?\w+\s*(:\s*register\s*\(\s*t\d+\s*(,\s*space0\s*)?\))?\s*;?)");
	
		return type.starts_with("Texture2D") && std::regex_match(declaration.begin(), declaration.end(), texture);
	}

	unsigned start = 0;
	Text buffer;

	if (!IsMaterialValue(type))
	{
		return false;
	}

	if (kind != DxcCursor_UnexposedDecl ||
		!GetRange(*parent.Get(), source, start, buffer))
	{
		return false;
	}

	static const std::regex header(R"(^cbuffer\s+\w+\s*:\s*register\s*\(\s*b5\s*(,\s*space0\s*)?\)\s*)");

	const auto prefix = buffer.substr(0, buffer.find('{'));
	return std::regex_match(prefix.begin(), prefix.end(), header);
}

bool ReadDeclaration(
	IDxcTranslationUnit& unit,
	IDxcCursor& cursor,
	Text source,
	ShaderVariableDeclaration& variable,
	unsigned& start)
{
	ComPtr<IDxcSourceRange> range;
	DxcObjectArray<IDxcToken> tokens;
	Text declaration;

	if (!GetRange(cursor, source, start, declaration) ||
		FAILED(cursor.GetExtent(&range)) ||
		FAILED(unit.Tokenize(range.Get(), &tokens.data, &tokens.count)))
	{
		return false;
	}

	unsigned first = 0;
	unsigned last = 0;
	int depth = 0;
	bool initializer = false;

	for (unsigned i = 0; i < tokens.count; ++i)
	{
		ComPtr<IDxcSourceRange> extent;
		unsigned begin = 0;
		unsigned end = 0;

		DxcTokenKind kind{};
		auto* token = tokens.data[i];

		if (FAILED(token->GetExtent(&extent)) ||
			FAILED(extent->GetOffsets(&begin, &end)) ||
			FAILED(token->GetKind(&kind)))
		{
			return false;
		}

		if (begin >= start + declaration.size())
		{
			break;
		}

		if (kind == DxcTokenKind_Comment)
		{
			continue;
		}

		Text word = source.substr(begin, end - begin);

		if (word == ";" || (word == "," && depth == 0))
		{
			break;
		}

		if (word == "=")
		{
			initializer = true;
			continue;
		}

		if (word == "(" || word == "{" || word == "[")
		{
			++depth;
		}
		else if (word == ")" || word == "}" || word == "]")
		{
			--depth;
		}

		if (initializer)
		{
			if (!first)
			{
				first = begin;
			}

			last = end;
		}
	}

	variable.defaultValue = source.substr(first, last - first);
	return true;
}

bool HasMultipleDeclarators(Text tail)
{
	static const std::regex tokens(R"tag(//[^\r\n]*|/\*[\s\S]*?\*/|"(\\.|[^"\\])*"|[(){}\[\],;])tag");

	int depth = 0;
	using Iterator = std::regex_iterator<Text::const_iterator>;
	const Iterator end;

	for (Iterator it(tail.begin(), tail.end(), tokens); it != end; ++it)
	{
		const char symbol = *(*it)[0].first;

		if (depth == 0 && (symbol == ',' || symbol == ';'))
		{
			return symbol == ',';
		}

		if (symbol == '(' || symbol == '{' || symbol == '[')
		{
			++depth;
		}
		else if (symbol == ')' || symbol == '}' || symbol == ']')
		{
			--depth;
		}
	}

	return false;
}

void MatchParameter(
	IDxcCursor& cursor,
	Text source,
	unsigned start,
	ShaderVariableDeclaration& variable,
	ShaderAnalysisResult& analysis)
{
	static const std::regex gap(R"((\s|//[^\r\n]*|/\*[\s\S]*?\*/)*)");
	
	ShaderMacroExpansion* tag = nullptr;
	unsigned boundary = start;
	bool duplicate = false;

	for (auto it = analysis.macros.rbegin(); it != analysis.macros.rend(); ++it)
	{
		if (it->name != "MATERIAL_PARAMETER" ||
			it->sourcePath != variable.sourcePath ||
			it->endOffset > boundary)
		{
			continue;
		}

		const auto between = source.substr(it->endOffset, boundary - it->endOffset);

		if (!std::regex_match(between.begin(), between.end(), gap))
		{
			break;
		}

		if (it->matched)
		{
			return;
		}

		if (tag)
		{
			duplicate = true;
		}
		else
		{
			tag = &*it;
		}

		it->matched = true;
		boundary = it->sourceOffset;
	}

	if (!tag)
	{
		return;
	}

	auto reject = [&](Text reason)
		{
			analysis.diagnostics +=
				Utf8(tag->sourcePath) +
				"@" +
				std::to_string(tag->sourceOffset) +
				": " +
				std::string(reason) +
				"\n";
			
			analysis.result = rendering::Result::Failure("Invalid material parameter.");
		};

	if (duplicate)
	{
		reject("duplicate MATERIAL_PARAMETER");
		return;
	}

	if (HasMultipleDeclarators(source.substr(variable.sourceOffset)))
	{
		reject("multiple declarators in MATERIAL_PARAMETER");
		return;
	}

	if (!IsParameterScope(cursor, source, variable.type))
	{
		reject("invalid MATERIAL_PARAMETER target");
		return;
	}

	variable.materialArguments = tag->arguments;
}

// Extract variable declaration information from a cursor in the shader source.
rendering::Result ExtractVariable(
	IDxcCursor& cursor,
	ShaderVariableDeclaration& output)
{
	//----------------------------------------------------------------
	// Retrieve the name of the variable.
	//----------------------------------------------------------------
	LPSTR rawName = nullptr;

	HRESULT hr = cursor.GetSpelling(&rawName);

	DxcString name(rawName, &CoTaskMemFree);

	if (FAILED(hr) || !name)
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve variable name.");
	}

	//----------------------------------------------------------------
	// Retrieve the type of the variable.
	//----------------------------------------------------------------
	ComPtr<IDxcType> type;

	hr = cursor.GetCursorType(type.GetAddressOf());

	if (FAILED(hr) || !type)
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve variable type.");
	}
	
	//----------------------------------------------------------------
	// Retrieve the type name of the variable.
	//----------------------------------------------------------------
	LPSTR rawTypeName = nullptr;

	hr = type->GetSpelling(&rawTypeName);

	DxcString typeName(rawTypeName, &CoTaskMemFree);

	if (FAILED(hr) || !typeName)
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve variable type name.");
	}

	output.name = name.get();
	output.type = typeName.get();

	//----------------------------------------------------------------
	// Retrive the source location of the variable declaration.
	//----------------------------------------------------------------
	return GetSourceLocation(cursor, output.sourcePath, output.sourceOffset);
}

// Extract macro expansion information from a cursor in the shader source.
rendering::Result ExtractMacro(
	IDxcCursor& cursor,
	ShaderMacroExpansion& output)
{
	LPSTR rawName = nullptr;

	HRESULT hr = cursor.GetSpelling(&rawName);

	DxcString name(rawName, &CoTaskMemFree);

	if (FAILED(hr) || !name)
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve macro name.");
	}

	output.name = name.get();

	return GetSourceLocation(cursor, output.sourcePath, output.sourceOffset);
}

// Extract variable declarations and macro expansions from
// the cursor by depth-first traversal of the cursor tree.
rendering::Result ExtractDeclarations(
	IDxcCursor& cursor,
	IDxcTranslationUnit& unit,
	const rendering::ShaderSource& source,
	ShaderAnalysisResult& analysis)
{
	DxcCursorKind kind {};

	if (FAILED(cursor.GetKind(&kind)))
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve cursor kind.");
	}

	switch (kind)
	{
	case DxcCursor_VarDecl:
	case DxcCursor_FieldDecl:
	{
		ShaderVariableDeclaration variable;

		auto result = ExtractVariable(cursor, variable);

		if (!result.IsSuccess())
		{
			return result;
		}

		const Text text = SourceText(source, analysis, variable.sourcePath);
		unsigned start = 0;

		if (!ReadDeclaration(unit, cursor, text, variable, start))
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to read variable declaration." + variable.name);
		}

		MatchParameter(cursor, text, start, variable, analysis);
		analysis.variables.push_back(std::move(variable));

		break;
	}

	case DxcCursor_MacroExpansion:
	{
		ShaderMacroExpansion macro;

		auto result = ExtractMacro(cursor, macro);

		if (!result.IsSuccess())
		{
			return result;
		}

		if (macro.name == "MATERIAL_PARAMETER")
		{
			const Text text = SourceText(source, analysis, macro.sourcePath);
			unsigned start = 0;
			Text call;

			if (!GetRange(cursor, text, start, call) || !call.ends_with(')') ||
				call.find('(') == Text::npos)
			{
				return rendering::Result::Failure("Expected MATERIAL_PARAMETER(...).");
			}

			macro.endOffset = start + static_cast<unsigned>(call.size());
			const auto first = call.find('(') + 1;
			macro.arguments = call.substr(first, call.size() - first - 1);
		}

		analysis.macros.push_back(std::move(macro));

		break;
	}

	default:
		break;
	}

	DxcObjectArray<IDxcCursor> children;

	HRESULT hr = cursor.GetChildren(
		0,
		(std::numeric_limits<unsigned>::max)(),
		&children.count,
		&children.data);

	if (FAILED(hr))
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve cursor children.");
	}

	for (unsigned i = 0; i < children.count; ++i)
	{
		auto result = ExtractDeclarations(*children.data[i], unit, source, analysis);

		if (!result.IsSuccess())
		{
			return result;
		}
	}

	return analysis.result;
}

}	// namespace

ShaderAnalysisResult AnalyzeShaderSource(const rendering::ShaderSource& source)
{
	ComPtr<IDxcIntelliSense> intelliSense;
	ComPtr<IDxcIndex> index;
	ComPtr<IDxcTranslationUnit> translationUnit;

	ShaderAnalysisResult result;

	//----------------------------------------------------------------
	// Initialize DXC IntelliSense.
	//----------------------------------------------------------------
	HRESULT hr = DxcCreateInstance(
		CLSID_DxcIntelliSense,
		IID_PPV_ARGS(intelliSense.GetAddressOf()));

	if (FAILED(hr) || !intelliSense)
	{
		return Failure("Shader Analyzer: Failed to create DXC IntelliSense instance.");
	}

	//----------------------------------------------------------------
	// Create an index for the shader source.
	//----------------------------------------------------------------
	hr = intelliSense->CreateIndex(index.GetAddressOf());

	if (FAILED(hr) || !index)
	{
		return Failure("Shader Analyzer: Failed to create DXC index.");
	}

	//----------------------------------------------------------------
	// Prepare the shader source and analysis options.
	//----------------------------------------------------------------
	if (source.logicalPath.empty() ||
		source.text.size() > (std::numeric_limits<unsigned>::max)())
	{
		return Failure("Shader Analyzer: Invalid shader source.");
	}

	const std::string fileName = Utf8(source.logicalPath);

	ComPtr<IDxcUnsavedFile> unsavedFile;

	hr = intelliSense->CreateUnsavedFile(
		fileName.c_str(),
		source.text.c_str(),
		static_cast<unsigned>(source.text.size()),
		unsavedFile.GetAddressOf());

	if (FAILED(hr) || !unsavedFile)
	{
		return Failure("Shader Analyzer: Failed to create unsaved file.");
	}

	IDxcUnsavedFile* files[] =
	{
		unsavedFile.Get()
	};

	const char* arguments[] =
	{
		"-HV", "2018",
		"-I", "."
	};

	const auto flags = static_cast<DxcTranslationUnitFlags>(
		DxcTranslationUnitFlags_DetailedPreprocessingRecord |
		DxcTranslationUnitFlags_UseCallerThread);

	//----------------------------------------------------------------
	// Create a translation unit for the shader source.
	//----------------------------------------------------------------
	hr = index->ParseTranslationUnit(
		fileName.c_str(),
		arguments,
		static_cast<int>(std::size(arguments)),
		files,
		static_cast<unsigned>(std::size(files)),
		flags,
		translationUnit.GetAddressOf());

	if (FAILED(hr) || !translationUnit)
	{
		return Failure("Shader Analyzer: Failed to create translation unit.");
	}

	//----------------------------------------------------------------
	// Retrieve and check diagnostics from the translation unit.
	//----------------------------------------------------------------
	result.result = CollectDiagnostics(
		*translationUnit.Get(),
		result.diagnostics);

	if (!result.result.IsSuccess())
	{
		return result;
	}

	//----------------------------------------------------------------
	// Extract include information from the translation unit.
	//----------------------------------------------------------------
	result.result = ExtractIncludes(
		*translationUnit.Get(),
		source.logicalPath,
		result.includes);

	if (!result.result.IsSuccess())
	{
		return result;
	}

	//----------------------------------------------------------------
	// Extract variable declarations from the translation unit.
	//----------------------------------------------------------------
	ComPtr<IDxcCursor> root;

	hr = translationUnit->GetCursor(root.GetAddressOf());

	if (FAILED(hr) || !root)
	{
		result.result.succeeded = false;
		result.result.message = "Shader Analyzer: Failed to retrieve root cursor.";

		return result;
	}

	//----------------------------------------------------------------
	// Extract macro expansion information from the translation unit.
	//----------------------------------------------------------------
	result.result = ExtractDeclarations(
		*root.Get(),
		*translationUnit.Get(),
		source,
		result);

	for (const auto& macro : result.macros)
	{
		if (macro.name == "MATERIAL_PARAMETER" && !macro.matched)
		{
			result.diagnostics += Utf8(macro.sourcePath) + "@"
				+ std::to_string(macro.sourceOffset)
				+ ": invalid MATERIAL_PARAMETER target\n";

			result.result = rendering::Result::Failure("Invalid material parameter.");
		}
	}

	return result;
}

}
