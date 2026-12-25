#include "MaterialShaderWorkflow.h"
#include "MaterialFileDialog.h"

#include "Engine/Core/GUID/GuidGenerator.h"
#include "Engine/Core/Path/PathManager.h"
#include "Engine/Core/String/StringEncoding.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MetaFile.h"

#include "Renderer/Renderer.h"

#include <shellapi.h>

#include <exception>

namespace
{
namespace fs = std::filesystem;
using MaterialFileDialog::PickMaterialFile;
using MaterialFileDialog::ReportError;

//----------------------------------------------------------------
// Material shader template.
//----------------------------------------------------------------
constexpr char MaterialShaderTemplate[] =
R"(#include "MeshMaterialInterface.hlsli"

void EvaluateVertex(inout MaterialVertex vertex)
{
}

float4 EvaluateSurface(SurfaceInput input)
{
	return float4(1.0f, 1.0f, 1.0f, 1.0f);
}

float GetAlphaCutoff()
{
	return 0.0f;
}
)";

bool WriteNewMaterialShader(const fs::path& path)
{
	// Create a new file for the material shader.
	const HANDLE file = CreateFileW(
		path.c_str(),
		GENERIC_WRITE,
		0,
		nullptr,
		CREATE_NEW,
		FILE_ATTRIBUTE_NORMAL,
		nullptr);

	if (file == INVALID_HANDLE_VALUE)
	{
		return false;
	}

	constexpr DWORD size = static_cast<DWORD>(sizeof(MaterialShaderTemplate) - 1);
	DWORD written = 0;

	// Write the template to the file and check whether the write was successful.
	const bool complete =
		WriteFile(file, MaterialShaderTemplate, size, &written, nullptr) &&
		written == size;

	CloseHandle(file);

	if (!complete)
	{
		DeleteFileW(path.c_str());
	}

	return complete;
}

}

namespace MaterialShaderWorkflow
{

bool NewMaterialShader(AssetManager& assetManager)
{
	const HWND owner = GetActiveWindow();

	try
	{
		//---------------------------------------------------------------
		// Pick a path for the new shader.
		//---------------------------------------------------------------
		const fs::path root = fs::canonical(fs::path(assetManager.GetAssetRoot()));
		const COMDLG_FILTERSPEC filter{ L"Material Shader (*.hlsl)", L"*.hlsl" };
		const fs::path selected = PickMaterialFile(owner, root, true, filter, L"hlsl", L"NewMaterialShader.hlsl");

		if (selected.empty())
		{
			return false;
		}

		const fs::path directory = fs::canonical(selected.parent_path());
		const fs::path relative = directory.lexically_relative(root);

		if (relative.empty() ||
			relative.has_root_path() ||
			*relative.begin() == L".." ||
			!fs::is_directory(directory))
		{
			ReportError(owner, L"Choose an existing folder inside the project asset directory.");
			return false;
		}

		const fs::path destination = directory / selected.filename();
		auto sidecar = destination;
		sidecar += L".meta";

		if (fs::exists(destination) || fs::exists(sidecar))
		{
			ReportError(owner, L"A shader or its metadata already exists at that path.");
			return false;
		}

		const std::string metadataBase = destination.string();
		if (fs::path(metadataBase) != destination)
		{
			ReportError(owner, L"The destination path cannot be represented in the asset catalog.");
			return false;
		}

		const Guid guid = GuidGenerator::Generate();
		if (!guid.IsValid())
		{
			ReportError(owner, L"Could not generate a shader GUID.");
			return false;
		}

		//----------------------------------------------------------------
		// Create the new shader file with template content.
		//----------------------------------------------------------------
		if (!WriteNewMaterialShader(destination))
		{
			ReportError(owner, L"Could not create the material shader.");
			return false;
		}

		if (!MetaFile::Save(metadataBase, guid, MetaFile::WriteMode::CreateNew, "MaterialShader"))
		{
			if (!DeleteFileW(destination.c_str()))
			{
				ReportError(owner, L"Could not remove the shader after metadata creation failed.");
				return false;
			}

			ReportError(owner, L"Could not create shader metadata.");
			return false;
		}

		//----------------------------------------------------------------
		// Refresh the asset catalog to recognize the new shader.
		//----------------------------------------------------------------
		AssetCatalogError catalogError{};

		if (!assetManager.Refresh(&catalogError))
		{
			const auto detail = StringEncoding::Utf8ToWide(catalogError.message);
			const std::wstring message = L"Shader created, but the asset catalog could not be refreshed.\n" + detail;
			ReportError(owner, message.c_str());
			return false;
		}

		//----------------------------------------------------------------
		// Launch Visual Studio to edit the shader.
		//----------------------------------------------------------------
		return OpenMaterialShaderWithPath(destination);
	}
	catch (const std::exception&)
	{
		ReportError(owner, L"Could not resolve the shader path or complete the file operation.");
		return false;
	}
	
}

bool OpenMaterialShader()
{
	const HWND owner = GetActiveWindow();
	const fs::path folder = PathManager::Resolve("asset");
	const COMDLG_FILTERSPEC filter{ L"HLSL (*.hlsl)", L"*.hlsl" };

	// Prompt the user to select a material shader file to open.
	const fs::path selected = PickMaterialFile(owner, folder, false, filter, L"hlsl");

	if (selected.empty())
	{
		return false;
	}

	return OpenMaterialShaderWithPath(selected);
}

bool OpenMaterialShaderWithPath(const std::filesystem::path& selected)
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

		if (metadata->type != "MaterialShader")
		{
			ReportError(owner, L"The selected HLSL file is not a Material Shader asset.");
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

bool UpdatePreviewMaterialShader(
	const Guid& shaderAssetId,
	rendering::Renderer& renderer,
	AssetManager& assetManager,
	MaterialEditState& editingState,
	MaterialPreviewState& previewState)
{
	if (!shaderAssetId.IsValid())
	{
		return false;
	}

	//---------------------------------------------------------------
	// Update preview state
	//---------------------------------------------------------------
	auto materialHandle = previewState.GetPreviewMaterialHandle();
	
	// Preview state must have a valid material handle to update the shader.
	if (!materialHandle.has_value())
	{
		return false;
	}

	rendering::ShaderMaterialDesc desc;
	auto result = renderer.GetMaterialDesc(*materialHandle, desc);

	if (!result.IsSuccess())
	{
		return false;
	}

	// Update the shader handle in the material description with the new shader asset ID.
	const auto shaderHandle = assetManager.LoadAsset(shaderAssetId).GetHandle<MaterialShaderAssetHandle>();
	const auto* shader = shaderHandle ? assetManager.FindAssetContent(*shaderHandle) : nullptr;

	if (!shader)
	{
		return false;
	}

	desc.shader = shader->handle;
	result = renderer.UpdateMaterial(*materialHandle, desc);

	if (!result.IsSuccess())
	{
		return false;
	}


	//---------------------------------------------------------------
	// Update the editing state.
	//---------------------------------------------------------------


	return true;
}

}
