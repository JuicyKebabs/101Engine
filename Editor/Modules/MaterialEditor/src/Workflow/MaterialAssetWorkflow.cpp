#include "MaterialAssetWorkflow.h"
#include "MaterialFileDialog.h"

#include "Renderer/Renderer.h"

#include "Engine/Core/GUID/GuidGenerator.h"
#include "Engine/Core/Path/PathManager.h"
#include "Engine/Core/String/StringEncoding.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MetaFile.h"

#include <utility>

namespace
{

namespace fs = std::filesystem;
using MaterialFileDialog::PickMaterialFile;
using MaterialFileDialog::ReportError;

void ReportError(HWND owner, const rendering::Result& result)
{
	const auto message = StringEncoding::Utf8ToWide(result.message);
	ReportError(owner, message.empty() ? L"Material file operation failed." : message.c_str());
}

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

rendering::Result MaterialAssetToShaderDesc(
	const MaterialAsset& asset,
	rendering::ShaderMaterialDesc& output,
	AssetManager& assetManager)
{
	const auto loadedShader = assetManager.LoadAsset(asset.shader);
	const auto shaderHandle = loadedShader.GetHandle<MaterialShaderAssetHandle>();
	const auto* shader = shaderHandle ? assetManager.FindAssetContent(*shaderHandle) : nullptr;

	if (!shader)
	{
		if (!loadedShader.result.IsSuccess())
		{
			return loadedShader.result;
		}

		return {false, "The preview requires a material shader asset."};
	}

	rendering::ShaderMaterialDesc candidate;

	candidate.shader = shader->handle;
	candidate.renderSettings = asset.renderSettings;
	candidate.parameters.reserve(asset.parameters.size());

	// Convert parameters.
	for (const auto& assetParam : asset.parameters)
	{
		rendering::MaterialParameter parameter;
		auto result = ConvertMaterialParameter(assetParam, [&](const Guid& guid)
		{
			const auto handle = assetManager.LoadAsset(guid).GetHandle<TextureAssetHandle>();
			const auto* texture = handle ? assetManager.FindAssetContent(*handle) : nullptr;
			return texture ? texture->texture : rendering::TextureHandle{};
		}, parameter);

		if (!result.IsSuccess())
		{
			return result;
		}

		candidate.parameters.push_back(std::move(parameter));
	}

	output = std::move(candidate);

	return {};
}

bool ApplyMaterialAssetToPreview(
	HWND owner,
	rendering::Renderer& renderer,
	AssetManager& assetManager,
	MaterialPreviewState& state,
	const MaterialAsset& snapshot)
{
	if (!state.NeedsAssetUpdate(snapshot))
	{
		return true;
	}

	

	rendering::ShaderMaterialDesc desc;
	const auto prepared = MaterialAssetToShaderDesc(snapshot, desc, assetManager);

	if (!prepared.IsSuccess())
	{
		ReportError(owner, prepared);
		return false;
	}

	auto previewHandle = state.GetPreviewMaterialHandle();

	if (!previewHandle.has_value())
	{// Create a new material for the preview if one does not exist.
		auto result = renderer.RegisterMaterial(desc);

		if (!result.result.IsSuccess())
		{
			ReportError(owner, result.result);
			return false;
		}

		state.SetPreviewMaterialHandle(result.handle);
	}
	else
	{// Update the existing preview material with the new asset data.
		auto result = renderer.UpdateMaterial(previewHandle.value(), desc);

		if (!result.IsSuccess())
		{
			ReportError(owner, result);
			return false;
		}
	}

	return true;

}

}

namespace MaterialAssetWorkflow
{

void NewMaterial(
	rendering::Renderer& renderer,
	AssetManager& assetManager,
	MaterialEditState& editingState,
	MaterialPreviewState& previewState)
{
	const HWND owner = GetActiveWindow();

	const fs::path templatePath = ProjectMaterialsFolder() / L"SimplePBR.material";

	MaterialAsset asset;
	const auto result = ::LoadMaterialAsset(templatePath, asset);

	if (!result.IsSuccess())
	{
		ReportError(owner, result);
		return;
	}

	editingState.StartNewMaterial(std::move(asset));
	ApplyMaterialAssetToPreview(owner, renderer, assetManager, previewState, *editingState.GetEditingAsset());
}

void OpenMaterial(
	rendering::Renderer& renderer,
	AssetManager& assetManager,
	MaterialEditState& editingState,
	MaterialPreviewState& previewState)
{
	const HWND owner = GetActiveWindow();
	auto path = PickMaterialFile(owner, InitialFolder(editingState), false);

	if (path.empty())
	{
		return;
	}

	MaterialAsset asset;
	const auto result = ::LoadMaterialAsset(path, asset);

	if (!result.IsSuccess())
	{
		ReportError(owner, result);
		return;
	}

	editingState.OpenMaterialAsset(std::move(path), std::move(asset));
	ApplyMaterialAssetToPreview(owner, renderer, assetManager, previewState, *editingState.GetEditingAsset());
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
