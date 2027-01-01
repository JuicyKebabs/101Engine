#include "MaterialShaderWorkflow.h"
#include "MaterialAssetWorkflow.h"
#include "Core/MaterialFileDialog.h"

#include "Engine/Core/Path/PathManager.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MetaFile.h"

#include "Renderer/Renderer.h"
#include "RendererAssets/AssetFiles.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>
#include <shellapi.h>
#include <exception>

namespace
{
namespace fs = std::filesystem;
using MaterialFileDialog::ReportError;

const AssetEntry* FindMaterialShader(
	const AssetManager& assetManager,
	const Guid& shaderId)
{
	const HWND owner = GetActiveWindow();

	if (!shaderId.IsValid())
	{
		ReportError(owner, L"The material has no valid shader GUID.");
		return nullptr;
	}

	const auto* entry = assetManager.GetAssetEntry(shaderId);

	if (!entry || entry->type != AssetType::MaterialShader)
	{
		ReportError(owner, L"The material shader is missing from the asset catalog or has the wrong type.");
		return nullptr;
	}

	return entry;
}

bool OpenMaterialShaderWithPath(
	const std::filesystem::path& selected,
	const Guid& expectedShaderId)
{
	const HWND owner = GetActiveWindow();

	try
	{
		if (selected.empty())
		{
			return false;
		}

		const fs::path path = fs::absolute(selected);
		const bool isHlsl = CompareStringOrdinal(path.extension().c_str(), -1, L".hlsl", -1, TRUE) == CSTR_EQUAL;

		if (!isHlsl || !fs::is_regular_file(path))
		{
			ReportError(owner, L"Select an existing .hlsl file.");
			return false;
		}

		const std::string metadataBase = path.string();

		if (fs::path(metadataBase) != path)
		{
			ReportError(owner, L"The shader path cannot be represented in the asset catalog.");
			return false;
		}

		// Load meta file and check if the selected file is a Material Shader asset.
		const auto metadata = MetaFile::TryLoadMetadata(metadataBase);

		if (!metadata)
		{
			ReportError(owner, L"The shader metadata is missing or invalid.");
			return false;
		}

		if (metadata->type != "MaterialShader" || metadata->guid != expectedShaderId)
		{
			ReportError(owner, L"The HLSL metadata does not match the material shader.");
			return false;
		}

		const fs::path devenv = L"C:\\Program Files\\Microsoft Visual Studio\\18\\Community\\Common7\\IDE\\devenv.exe";
		const fs::path directory = path.parent_path();
		const std::wstring arguments = L"/Edit \"" + path.wstring() + L"\"";

		const auto launched =
			ShellExecuteW(
				owner,
				L"open",
				devenv.c_str(),
				arguments.c_str(),
				directory.c_str(),
				SW_SHOWNORMAL);

		if (reinterpret_cast<INT_PTR>(launched) <= 32)
		{
			ReportError(owner, L"Could not open the material shader in Visual Studio.");
			return false;
		}

		return true;
	}
	catch (const std::exception&)
	{
		ReportError(owner, L"Could not resolve the material shader path.");
		return false;
	}
}


}	// namespace

namespace MaterialShaderWorkflow
{

bool OpenMaterialShaderSource(AssetManager& assetManager, MaterialEditState& editingState)
{
	const HWND owner = GetActiveWindow();

	if (editingState.GetShaderSourceEditMode() != ShaderSourceEditMode::HLSL)
	{
		ReportError(owner, L"Material shader source can be opened only in HLSL mode.");
		return false;
	}

	const auto* asset = editingState.GetEditingAsset();

	if (!asset)
	{
		ReportError(owner, L"Open or create a material first.");
		return false;
	}

	if (editingState.IsShaderSourceUnsaved())
	{
		ReportError(owner, L"Save the material asset before opening the shader source.");
		return false;
	}

	const auto* entry = FindMaterialShader(assetManager, asset->shader);

	if (!entry)
	{
		return false;
	}

	try
	{
		const auto root = fs::absolute(assetManager.GetAssetRoot());
		const auto path = (root / fs::u8path(entry->relativePath)).lexically_normal();

		return OpenMaterialShaderWithPath(path, entry->guid);
	}
	catch (const std::exception&)
	{
		ReportError(owner, L"Could not resolve the material shader path.");
		return false;
	}
}

bool LoadMaterialShaderSource(
	AssetManager& assetManager,
	const Guid& shaderId,
	std::string& output)
{
	const HWND owner = GetActiveWindow();
	const auto* entry = FindMaterialShader(assetManager, shaderId);

	if (!entry)
	{
		return false;
	}

	try
	{
		const auto root = fs::absolute(assetManager.GetAssetRoot());
		const auto relativePath = fs::u8path(entry->relativePath);
		const auto shaderPath = (root / relativePath).lexically_normal();
		const auto metadata = MetaFile::TryLoadMetadata(shaderPath.string());

		if (!metadata || metadata->type != "MaterialShader" || metadata->guid != shaderId)
		{
			ReportError(owner, L"The HLSL metadata does not match the referenced shader.");
			return false;
		}

		std::vector<std::byte> bytes;

		const auto result = rendering::assets::LoadShader(root, relativePath, bytes);

		if (!result.IsSuccess())
		{
			ReportError(owner, result);
			return false;
		}

		std::string source(
			reinterpret_cast<const char*>(bytes.data()),
			bytes.size());

		if (source.find('\0') != std::string::npos)
		{
			ReportError(owner, L"The HLSL source contains a null byte. Save the file as UTF-8.");
			return false;
		}

		output = std::move(source);
		return true;
	}
	catch (const std::exception& error)
	{
		const auto failure = rendering::Result::Failure(
			std::string("Material Editor: Failed to read the HLSL source. ") +
			error.what());

		ReportError(owner, failure);
		return false;
	}
}

bool OnCompileMaterial(AssetManager& assetManager, MaterialEditState& editingState)
{
	if (editingState.GetShaderSourceEditMode() != ShaderSourceEditMode::HLSL)
	{
		ReportError(
			GetActiveWindow(),
			L"Material compilation is currently available only in HLSL mode.");

		return false;
	}

	const auto* asset = editingState.GetEditingAsset();

	if (!asset)
	{
		ReportError(GetActiveWindow(), L"Open or create a material first.");
		return false;
	}

	std::string source;

	if (!LoadMaterialShaderSource(assetManager, asset->shader, source))
	{
		return false;
	}

	editingState.ApplyLoadedShaderSource(std::move(source));
	return true;
}

}	// namespace MaterialShaderWorkflow