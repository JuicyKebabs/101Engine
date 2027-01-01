#include "MaterialAssetWorkflow.h"
#include "MaterialShaderWorkflow.h"
#include "Core/MaterialFileDialog.h"

#include "Renderer/Renderer.h"

#include "Engine/Core/GUID/GuidGenerator.h"
#include "Engine/Core/Path/PathManager.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MetaFile.h"

#include <utility>
#include <array>
#include <fstream>
#include <stdexcept>
#include <type_traits>
#include <system_error>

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

fs::path ExtendedStagingPath(const fs::path& absolutePath)
{
	const auto& path = absolutePath.native();

	if (path.starts_with(LR"(\\?\)"))
	{
		return absolutePath;
	}

	if (path.starts_with(LR"(\\)"))
	{
		return fs::path(LR"(\\?\UNC\)" + path.substr(2));
	}

	return fs::path(LR"(\\?\)" + path);
}

void RemoveSaveArtifact(const fs::path& path, std::wstring& failures)
{
	std::error_code error;
	fs::remove(path, error);

	if (error)
	{
		failures += L"\n" + path.wstring()
			+ L" (Win32 error " + std::to_wstring(error.value()) + L")";
	}
}

bool SaveNewMaterialPair(
	HWND owner,
	AssetManager& assetManager,
	MaterialEditState& state,
	fs::path destination)
{
	const auto* edited = state.GetEditingAsset();

	if (!edited || state.GetShaderSourceEditMode() != ShaderSourceEditMode::HLSL)
	{
		ReportError(owner, L"Saving requires an HLSL material.");
		return false;
	}

	try
	{
		// Resolve the destination inside the project asset directory.
		const auto root = fs::canonical(assetManager.GetAssetRoot());
		destination = fs::canonical(destination.parent_path()) / destination.filename();
		const auto relative = destination.lexically_relative(root);

		if (relative.empty() || relative.has_root_path() || *relative.begin() == L"..")
		{
			ReportError(owner, L"Choose a folder inside the project asset directory.");
			return false;
		}

		if (destination.extension() != L".material" || destination.stem().empty())
		{
			ReportError(owner, L"Choose a name ending in .material.");
			return false;
		}
		
		// Prepare the shader source file path
		// with the same name as the material asset.
		auto shaderPath = destination;
		shaderPath.replace_extension(L".hlsl");

		const auto sidecar = [](fs::path path)
			{
				path += L".meta";
				return path;
			};

		// Publish the shader before the material that references it.
		const std::array<fs::path, 4> targets = {
			sidecar(shaderPath),
			shaderPath,
			sidecar(destination),
			destination
		};

		// Check that none of the target files already exist.
		for (const auto& target : targets)
		{
			if (target.native().size() >= MAX_PATH)
			{
				ReportError(owner, L"The asset or its metadata exceeds the catalog path limit.");
				return false;
			}

			if (fs::exists(target))
			{
				ReportError(owner, (L"Destination already exists:\n" + target.wstring()).c_str());
				return false;
			}

			if (fs::path(target.string()) != target)
			{
				ReportError(owner, L"The asset catalog cannot represent this path.");
				return false;
			}
		}

		// First save uses the editing source.
		// Save As duplicates the source referenced by the original material.
		std::string source;

		if (state.HasSavedAsset())
		{
			// The material has been saved before, so the shader source must be loaded
			// from disk to ensure that the saved source matches the original source.
			const bool loaded =
				MaterialShaderWorkflow::LoadMaterialShaderSource(
					assetManager,
					edited->shader,
					source);

			if (!loaded)
			{
				return false;
			}

			if (source != state.GetEditingShaderSource() || state.IsShaderSourceUnsaved())
			{
				ReportError(owner, L"The HLSL source has changed. Compile it before Save As.");
				return false;
			}
		}
		else
		{
			source = state.GetEditingShaderSource();
		}

		if (source.empty() || source.find('\0') != std::string::npos)
		{
			ReportError(owner, L"The HLSL source is empty or contains a null byte.");
			return false;
		}

		// Allocate independent identities for both new assets.
		const Guid materialId = GuidGenerator::Generate();
		const Guid shaderId = GuidGenerator::Generate();

		if (!materialId.IsValid() || !shaderId.IsValid() || materialId == shaderId)
		{
			ReportError(owner, L"Could not generate distinct asset GUIDs.");
			return false;
		}

		MaterialAsset snapshot = *edited;
		snapshot.shader = shaderId;

		// Prepare the complete editing state before publishing any files.
		static_assert(std::is_nothrow_move_assignable_v<MaterialEditState>);

		MaterialEditState next;
		next.OpenMaterialAsset(destination, snapshot, source);

		const auto staging = ExtendedStagingPath(
			destination.parent_path() /
			(materialId.ToString() +
				".asset-tmp"));
		
		const auto shader = staging / L"shader.tmp";
		const auto material = staging / L"material.tmp";

		const std::array<fs::path, 4> staged = {
			sidecar(shader),
			shader,
			sidecar(material),
			material
		};

		if (!fs::create_directory(staging))
		{
			ReportError(owner, L"Could not create a staging directory.");
			return false;
		}

		std::size_t published = 0;
		bool stagingRemoved = false;

		try
		{
			// Write the HLSL source without changing its line endings.
			std::ofstream file(shader, std::ios::binary);
			file.write(source.data(), static_cast<std::streamsize>(source.size()));
			file.close();

			if (!file)
			{
				throw std::runtime_error("Could not write the HLSL file.");
			}

			const auto saved = ::SaveMaterialAsset(material, snapshot);

			if (!saved.IsSuccess())
			{
				throw std::runtime_error(saved.message);
			}

			const auto mode = MetaFile::WriteMode::CreateNew;

			if (!MetaFile::Save(shader.string(), shaderId, mode, "MaterialShader") ||
				!MetaFile::Save(material.string(), materialId, mode))
			{
				throw std::runtime_error("Could not write asset metadata.");
			}

			// Move each file without replacing an existing destination.
			for (; published < targets.size(); ++published)
			{
				if (!MoveFileExW(
					staged[published].c_str(),
					targets[published].c_str(),
					MOVEFILE_WRITE_THROUGH))
				{
					const auto error = GetLastError();

					throw std::runtime_error(
						"Could not publish asset. Win32 error: "
						+ std::to_string(error));
				}
			}

			if (!RemoveDirectoryW(staging.c_str()))
			{
				const auto error = GetLastError();
				throw std::runtime_error(
					"Could not remove the staging directory. Win32 error: "
					+ std::to_string(error));
			}

			stagingRemoved = true;
			AssetCatalogError error{};

			if (!assetManager.Refresh(&error))
			{
				throw std::runtime_error("Catalog refresh failed: " + error.message);
			}
		}
		catch (...)
		{
			std::wstring failures;

			while (published > 0)
			{
				--published;
				RemoveSaveArtifact(targets[published], failures);
			}

			if (!stagingRemoved)
			{
				for (const auto& temp : staged)
				{
					RemoveSaveArtifact(temp, failures);
				}

				RemoveSaveArtifact(staging, failures);
			}

			if (!failures.empty())
			{
				const std::wstring message =
					L"Rollback incomplete. Check the following paths before retrying:"
					+ failures;

				ReportError(owner, message.c_str());
			}

			throw;
		}

		state = std::move(next);
		return true;
	}
	catch (const std::exception& error)
	{
		const auto failure = rendering::Result::Failure(
			std::string("Could not save the material: ") +
			error.what());

		ReportError(owner, failure);
		return false;
	}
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

	std::string shaderSource;

	bool isLoaded =
		MaterialShaderWorkflow::LoadMaterialShaderSource(
			assetManager,
			asset.shader,
			shaderSource);

	if (!isLoaded)
	{
		return;
	}

	editingState.OpenMaterialAsset(
		std::move(path),
		std::move(asset),
		std::move(shaderSource));
}

bool SaveMaterial(AssetManager& assetManager, MaterialEditState& editingState)
{
	const auto& path = editingState.GetAssetPath();

	if (path.empty())
	{
		return SaveMaterialAs(assetManager, editingState);
	}

	return SaveTo(GetActiveWindow(), path, editingState);
}

bool SaveMaterialAs(AssetManager& assetManager, MaterialEditState& editingState)
{
	if (!editingState.HasAsset())
	{
		return false;
	}

	const HWND owner = GetActiveWindow();
	auto path = PickMaterialFile(owner, InitialFolder(editingState), true);

	if (path.empty())
	{
		return false;
	}

	return SaveNewMaterialPair(owner, assetManager, editingState, std::move(path));
}

}
