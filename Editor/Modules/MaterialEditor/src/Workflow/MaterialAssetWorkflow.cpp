#include "MaterialAssetWorkflow.h"
#include "MaterialShaderWorkflow.h"
#include "Core/MaterialFileDialog.h"

#include "Renderer/Renderer.h"

#include "Engine/Core/GUID/GuidGenerator.h"
#include "Engine/Core/Path/PathManager.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MetaFile.h"

#include <utility>

namespace
{

namespace fs = std::filesystem;
using MaterialFileDialog::PickMaterialFile;
using MaterialFileDialog::ReportError;

fs::path ProjectMaterialsFolder()
{
	return fs::path(PathManager::Resolve("asset")) / L"materials";
}

fs::path InitialFolder(const MaterialEditState& state)
{
	const auto& path = state.GetAssetPath();
	return path.empty() ? ProjectMaterialsFolder() : path.parent_path();
}

bool SaveTo(HWND owner, fs::path path, MaterialEditState& state)
{
	const auto* edited = state.GetEditingAsset();

	if (!edited)
	{
		return false;
	}

	try
	{
		MaterialAsset snapshot = *edited;
		const fs::path root = fs::weakly_canonical(PathManager::Resolve("asset"));
		const fs::path relative = fs::weakly_canonical(path).lexically_relative(root);
		const bool projectAsset = !relative.empty() && !relative.has_root_path() &&
			*relative.begin() != L"..";

		fs::path sidecar;
		bool createdMetadata = false;

		if (projectAsset)
		{
			const std::string metadataBase = path.string();
			if (fs::path(metadataBase) != path)
			{
				ReportError(owner, L"The destination path cannot be represented in the asset catalog.");
				return false;
			}

			sidecar = path;
			sidecar += L".meta";

			if (fs::exists(sidecar))
			{
				if (!MetaFile::TryLoad(metadataBase))
				{
					ReportError(owner, L"The existing material metadata is invalid.");
					return false;
				}
			}
			else
			{
				const Guid guid = GuidGenerator::Generate();
				if (!MetaFile::Save(metadataBase, guid, MetaFile::WriteMode::CreateNew))
				{
					ReportError(owner, L"Could not create material metadata.");
					return false;
				}

				createdMetadata = true;
			}
		}

		const auto result = ::SaveMaterialAsset(path, snapshot);
		if (!result.IsSuccess())
		{
			if (createdMetadata && !DeleteFileW(sidecar.c_str()))
			{
				ReportError(owner, L"Could not remove the newly created material metadata.");
			}

			ReportError(owner, result);
			return false;
		}

		state.MarkSaved(std::move(path), std::move(snapshot));
		return true;
	}
	catch (const std::exception&)
	{
		ReportError(owner, L"Could not resolve the material path or complete the save operation.");
		return false;
	}
}

}

namespace MaterialAssetWorkflow
{

void NewMaterial(
	MaterialEditState& editingState,
	ShaderSourceEditMode editMode)
{
	std::string shaderSource;

	switch (editMode)
	{
	case ShaderSourceEditMode::HLSL:
		shaderSource = MaterialShaderWorkflow::MaterialShaderTemplate;
		break;

	case ShaderSourceEditMode::Graph:
		// Convert template graph nodes to HLSL source code.

		break;
	default:
		break;
	}

	MaterialAsset asset;

	editingState.StartNewMaterial(
		std::move(asset),
		std::move(shaderSource),
		editMode);
}

void OpenMaterial(
	rendering::Renderer& renderer,
	AssetManager& assetManager,
	MaterialEditState& editingState,
	MaterialPreviewState& previewState)
{
	// Open a file dialog to select a material asset to open.
	const HWND owner = GetActiveWindow();
	auto path = PickMaterialFile(owner, InitialFolder(editingState), false);

	if (path.empty())
	{
		return;
	}

	// Load the selected material asset.
	MaterialAsset asset;
	const auto result = LoadMaterialAsset(path, asset);

	if (!result.IsSuccess())
	{
		ReportError(owner, result);
		return;
	}

	// Update the editing state and preview with the loaded material asset.
	editingState.OpenMaterialAsset(std::move(path), std::move(asset));
}

bool SaveMaterial(MaterialEditState& editingState)
{
	const auto& path = editingState.GetAssetPath();

	if (path.empty())
	{
		return SaveMaterialAs(editingState);
	}

	return SaveTo(GetActiveWindow(), path, editingState);
}

bool SaveMaterialAs(MaterialEditState& editingState)
{
	if (!editingState.HasAsset())
	{
		return false;
	}

	const HWND owner = GetActiveWindow();
	auto path = PickMaterialFile(owner, InitialFolder(editingState), true);

	return !path.empty() && SaveTo(owner, std::move(path), editingState);
}

}
