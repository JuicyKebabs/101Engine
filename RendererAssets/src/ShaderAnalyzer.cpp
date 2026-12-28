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

rendering::Result CollectDiagnostics(
	IDxcTranslationUnit& translationUnit,
	std::string& output)
{
	unsigned count = 0;

	if (FAILED(translationUnit.GetNumDiagnostics(&count)))
	{
		return rendering::Result::Failure("Shader Analyzer: Failed to retrieve diagnostic count.");
	}

	bool hasError = false;

	for (unsigned i = 0; i < count; ++i)
	{
		ComPtr<IDxcDiagnostic> diagnostic;

		HRESULT hr = translationUnit.GetDiagnostic(i, diagnostic.GetAddressOf());

		if (FAILED(hr) || !diagnostic)
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to retrieve diagnostic.");
		}

		DxcDiagnosticSeverity severity{};

		if (FAILED(diagnostic->GetSeverity(&severity)))
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to retrieve diagnostic severity.");
		}

		LPSTR rawMessage = nullptr;

		const auto options =
			static_cast<DxcDiagnosticDisplayOptions>(
				DxcDiagnostic_DisplaySourceLocation |
				DxcDiagnostic_DisplayColumn |
				DxcDiagnostic_DisplaySeverity);

		hr = diagnostic->FormatDiagnostic(options, &rawMessage);

		DxcString message(rawMessage, &CoTaskMemFree);

		if (FAILED(hr))
		{
			return rendering::Result::Failure("Shader Analyzer: Failed to format diagnostic.");
		}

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

}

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
		result.variables,
		result.macros);

	return result;
}

}