#include "Core/MaterialFileDialog.h"
#include "Workflow/MaterialAssetWorkflow.h"
#include "Workflow/MaterialShaderWorkflow.h"
#include "Engine/Core/GUID/GuidGenerator.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/MetaFile.h"

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace
{
namespace fs = std::filesystem;

// The test executable supplies the destination and captures errors without opening UI.
fs::path selectedPath;
std::wstring diagnostics;
std::string failureMessage;

// Inject a competing writer or a real sharing violation immediately before a move.
// Only the workflow's four publication moves pass through this translation unit.
std::function<void(const fs::path&, const fs::path&)> beforeMove;

BOOL PublishForTest(LPCWSTR from, LPCWSTR to, DWORD flags)
{
	if (beforeMove)
	{
		beforeMove(from, to);
	}

	return MoveFileExW(from, to, flags);
}
}

// Keep the Win32 substitution local to this test. The framework's file writes are unchanged.
#define MoveFileExW PublishForTest
#include "Workflow/MaterialAssetWorkflow.cpp"
#undef MoveFileExW

namespace MaterialFileDialog
{
fs::path PickMaterialFile(HWND, const fs::path&, bool, COMDLG_FILTERSPEC, const wchar_t*, const wchar_t*)
{
	return selectedPath;
}

void ReportError(HWND, const wchar_t* message)
{
	diagnostics += message;
	diagnostics += L'\n';
}

void ReportError(HWND, const rendering::Result& result)
{
	failureMessage = result.message;
}
}

namespace
{
void Check(bool condition, const std::string& message)
{
	if (!condition)
	{
		throw std::runtime_error(message);
	}
}

std::string ReadBytes(const fs::path& path)
{
	std::ifstream input(path, std::ios::binary);
	Check(input.is_open(), "Cannot read " + path.string());
	input.exceptions(std::ios::badbit);
	return std::string(std::istreambuf_iterator<char>(input), {});
}

void WriteBytes(const fs::path& path, const std::string& bytes)
{
	std::ofstream file(path, std::ios::binary);
	file << bytes;
	file.close();
	Check(file.good(), "Cannot write " + path.string());
}

struct Fixture
{
	fs::path root;
	AssetManager catalog;
	MaterialEditState state;
	const std::string source = "// test\r\nfloat roughness = 0.25f;\r\n";

	Fixture()
	{
		const auto id = GuidGenerator::Generate();
		Check(id.IsValid(), "Could not allocate a temporary directory ID.");
		root = fs::canonical(fs::temp_directory_path()) / ("Pair-" + id.ToString());
		Check(fs::create_directory(root), "Could not create the test directory.");
	}

	~Fixture()
	{
		beforeMove = {};
		std::error_code error;
		fs::remove_all(ExtendedStagingPath(root), error);

		if (error)
		{
			std::wcerr << L"Cleanup failed: " << root << L'\n';
		}
	}

	void Start()
	{
		AssetCatalogError error{};
		const bool initialized = catalog.Initialize(root.string(), nullptr, nullptr, &error);
		Check(initialized, error.message);

		MaterialAsset asset;
		MaterialAssetParameter tint;
		tint.name = "Tint";
		tint.defaultValue = 0.25f;
		asset.parameters.push_back(tint);
		state.StartNewMaterial(std::move(asset), source, ShaderSourceEditMode::HLSL);
	}

	bool SaveAs(const fs::path& path)
	{
		diagnostics.clear();
		failureMessage.clear();
		selectedPath = path;
		return MaterialAssetWorkflow::SaveMaterialAs(catalog, state);
	}

	// Compare the persisted bytes, GUID references, catalog and editor together.
	Guid CheckPair(const fs::path& path)
	{
		auto shader = path;
		shader.replace_extension(L".hlsl");
		const auto materialMeta = MetaFile::TryLoadMetadata(path.string());
		const auto shaderMeta = MetaFile::TryLoadMetadata(shader.string());

		Check(materialMeta && materialMeta->guid.IsValid(), "Invalid material metadata.");
		Check(shaderMeta && shaderMeta->guid.IsValid() && shaderMeta->type == "MaterialShader",
			"Invalid shader metadata.");
		Check(materialMeta->guid != shaderMeta->guid, "Material and HLSL share a GUID.");

		const auto* materialEntry = catalog.GetAssetEntry(materialMeta->guid);
		const auto* shaderEntry = catalog.GetAssetEntry(shaderMeta->guid);
		Check(materialEntry && materialEntry->type == AssetType::Material, "Material not registered.");
		Check(shaderEntry && shaderEntry->type == AssetType::MaterialShader, "Shader not registered.");
		Check(root / materialEntry->relativePath == path && root / shaderEntry->relativePath == shader,
			"Catalog paths differ from the saved pair.");

		MaterialAsset saved;
		const auto loaded = LoadMaterialAsset(path, saved);
		Check(loaded.IsSuccess(), loaded.message);
		Check(saved.shader == shaderMeta->guid, "Material references the wrong HLSL GUID.");
		Check(state.GetEditingAsset() && *state.GetEditingAsset() == saved, "Editing state differs from disk.");
		Check(state.GetAssetPath() == path && state.HasSavedAsset(), "Saved path was not committed.");
		Check(!state.IsDirty() && !state.IsShaderSourceUnsaved(), "Saved values still appear dirty.");
		Check(state.NeedsPreviewUpdate(), "Preview update was not requested.");
		Check(ReadBytes(shader) == source && state.GetEditingShaderSource() == source, "Source bytes changed.");
		return materialMeta->guid;
	}

	Guid SaveFirst()
	{
		selectedPath = root / "A.material";
		Check(MaterialAssetWorkflow::SaveMaterial(catalog, state), "First Save failed.");
		return CheckPair(selectedPath);
	}

	// Start rejection cases with a dirty material and an already applied preview.
	void PrepareSaveAs()
	{
		SaveFirst();
		state.MarkPreviewUpdated();
		state.SetParameterValue("Tint", 0.8f);
		Check(state.IsDirty() && !state.NeedsPreviewUpdate(), "Invalid Save As precondition.");
	}

	void RejectSaveAs(const fs::path& destination)
	{
		const auto original = *state.GetEditingAsset();
		const auto path = state.GetAssetPath();
		const auto wasDirty = state.IsDirty();
		const auto wasPending = state.NeedsPreviewUpdate();
		const auto wasUnsaved = state.IsShaderSourceUnsaved();

		Check(!SaveAs(destination), "Save As unexpectedly succeeded.");
		Check(state.GetEditingAsset() && *state.GetEditingAsset() == original, "Failed save changed parameters or GUID.");
		Check(state.GetAssetPath() == path && state.HasSavedAsset(), "Failed save changed asset path.");
		Check(state.IsDirty() == wasDirty && state.IsShaderSourceUnsaved() == wasUnsaved, "Dirty flags changed.");
		Check(state.NeedsPreviewUpdate() == wasPending && !state.IsPreviewUpdateFailed(), "Preview state changed.");
		Check(state.GetEditingShaderSource() == source, "Failed save replaced the editing source.");
		Check(catalog.GetAssetEntry(original.shader) != nullptr, "Original shader disappeared from the catalog.");
		auto relative = destination.lexically_relative(root);
		Check(!catalog.GetAssetEntryByPath(relative.generic_string()), "Rejected material entered the catalog.");
		relative.replace_extension(".hlsl");
		Check(!catalog.GetAssetEntryByPath(relative.generic_string()), "Rejected shader entered the catalog.");
	}
};

using Files = std::map<fs::path, std::string>;

Files Snapshot(const fs::path& folder)
{
	Files files;

	for (const auto& item : fs::directory_iterator(folder))
	{
		Check(item.is_regular_file(), "Unexpected staging directory: " + item.path().string());
		files.emplace(item.path().filename(), ReadBytes(item.path()));
	}

	return files;
}

void FirstSave(Fixture& test)
{
	Check(test.state.IsDirty() && test.state.IsShaderSourceUnsaved(), "New material must be unsaved.");

	// Duplicate names fail serialization after the temporary HLSL has been written.
	const auto original = *test.state.GetEditingAsset();
	auto duplicate = original.parameters;
	duplicate.push_back(original.parameters.front());
	test.state.OverwriteParameterValues(duplicate);
	selectedPath = test.root / "A.material";
	Check(!MaterialAssetWorkflow::SaveMaterial(test.catalog, test.state), "Saved duplicate parameters.");
	Check(failureMessage.find("Duplicate parameter") != std::string::npos, "Did not reach serialization.");
	Check(fs::is_empty(test.root), "Failed first save left files or a staging directory.");
	Check(!test.state.HasSavedAsset() && test.state.GetAssetPath().empty(), "Failed first save committed a path.");
	Check(test.state.GetEditingAsset()->parameters == duplicate && test.state.GetEditingAsset()->shader == original.shader,
		"Failed first save changed parameters or assigned a shader.");
	Check(test.state.GetEditingShaderSource() == test.source && test.state.IsShaderSourceUnsaved() &&
		test.state.NeedsPreviewUpdate(), "Failed first save changed source or preview state.");

	test.state.OverwriteParameterValues(original.parameters);
	test.SaveFirst();
	Check(Snapshot(test.root).size() == 4, "Expected a material, HLSL and both sidecars.");
}

void SaveAs(Fixture& test)
{
	const auto firstId = test.SaveFirst();
	const auto firstShader = test.state.GetEditingAsset()->shader;
	const auto original = Snapshot(test.root);
	test.state.SetParameterValue("Tint", 0.8f);
	test.state.MarkPreviewUpdated();

	const auto path = test.root / "B.material";
	Check(test.SaveAs(path), "Save As failed.");
	const auto secondId = test.CheckPair(path);
	const auto secondShader = test.state.GetEditingAsset()->shader;
	Check(firstId != secondId && firstId != secondShader, "Reused the original material GUID.");
	Check(firstShader != secondShader && firstShader != secondId, "Reused the original shader GUID.");
	Check(std::get<float>(test.state.GetEditingAsset()->parameters.front().defaultValue) == 0.8f,
		"Save As lost the edited value.");
	Check(Snapshot(test.root).size() == 8, "Save As did not create a second complete pair.");

	for (const auto& [name, bytes] : original)
	{
		Check(ReadBytes(test.root / name) == bytes, "Save As changed " + name.string());
	}

	WriteBytes(test.root / "B.hlsl", "// edited copy");
	std::string source;
	Check(MaterialShaderWorkflow::LoadMaterialShaderSource(test.catalog, firstShader, source) &&
		source == test.source, "Editing the copy changed the original source.");
	Check(MaterialShaderWorkflow::LoadMaterialShaderSource(test.catalog, secondShader, source) &&
		source == "// edited copy", "Copy does not resolve to its own HLSL.");
}

void SourceValidation(Fixture& test)
{
	test.PrepareSaveAs();
	const auto shader = test.root / "A.hlsl";
	const auto meta = test.root / "A.hlsl.meta";
	const auto shaderId = test.state.GetEditingAsset()->shader;
	const auto destination = test.root / "B.material";

	// Change the sidecar while the catalog still contains the original identity.
	const auto rejectMetadata = [&]()
	{
		const auto before = Snapshot(test.root);
		std::string source = "unchanged";
		Check(!MaterialShaderWorkflow::LoadMaterialShaderSource(test.catalog, shaderId, source),
			"Invalid metadata accepted during reload.");
		Check(source == "unchanged", "Failed reload replaced its output.");
		test.RejectSaveAs(destination);
		Check(Snapshot(test.root) == before, "Invalid metadata caused a partial save.");
	};

	const auto original = ReadBytes(meta);
	Check(MetaFile::Save(shader.string(), GuidGenerator::Generate(), MetaFile::WriteMode::Replace,
		"MaterialShader"), "Cannot replace shader GUID.");
	rejectMetadata();
	Check(MetaFile::Save(shader.string(), shaderId, MetaFile::WriteMode::Replace, "Other"),
		"Cannot change shader type.");
	rejectMetadata();
	WriteBytes(meta, "invalid");
	rejectMetadata();
	fs::remove(meta);
	rejectMetadata();

	WriteBytes(meta, original);
	WriteBytes(shader, "// external change");
	const auto changed = Snapshot(test.root);
	test.RejectSaveAs(destination);
	Check(Snapshot(test.root) == changed, "Save As overwrote the external change.");
}

void LongPaths(Fixture& test)
{
	test.PrepareSaveAs();

	// The longest published path is the material sidecar. Staging adds two temporary GUIDs.
	const auto folder = test.root / "long";
	fs::create_directory(folder);
	const auto example = folder / "x.material.meta";
	Check(example.native().size() < MAX_PATH, "TEMP directory is too long for the boundary test.");
	const auto length = MAX_PATH - example.native().size();
	const auto destination = folder / (std::string(length, 'x') + ".material");
	const auto tooLong = folder / (std::string(length + 1, 'x') + ".material");

	test.RejectSaveAs(tooLong);
	Check(fs::is_empty(folder), "The length check left partial files.");
	Check(test.SaveAs(destination), "Save As failed at the last valid sidecar length.");
	test.CheckPair(destination);
	Check(Snapshot(folder).size() == 4, "Long path save left temporary files.");
}

void Rollback(Fixture& test)
{
	test.PrepareSaveAs();
	const auto original = Snapshot(test.root);
	const auto destination = test.root / "B.material";

	// A pre-existing sidecar must stop the save before the first move.
	const auto occupied = test.root / "B.material.meta";
	WriteBytes(occupied, "existing");
	const auto occupiedFiles = Snapshot(test.root);
	test.RejectSaveAs(destination);
	Check(Snapshot(test.root) == occupiedFiles, "Changed a pre-existing sidecar.");
	fs::remove(occupied);

	// Pass the existence checks, then race each of the four publication steps.
	for (int step = 0; step < 4; ++step)
	{
		int moves = 0;
		fs::path competitor;
		beforeMove = [&](const fs::path&, const fs::path& target)
		{
			if (moves++ == step)
			{
				competitor = target;
				WriteBytes(target, "competitor");
			}
		};

		test.RejectSaveAs(destination);
		beforeMove = {};
		Check(moves == step + 1 && !competitor.empty(), "Did not reach the requested publication step.");
		auto expected = original;
		expected.emplace(competitor.filename(), "competitor");
		Check(Snapshot(test.root) == expected, "Rollback lost the competitor or left published files.");
		fs::remove(competitor);
	}

	// A failed scan after publication must also undo both pairs of files.
	WriteBytes(test.root / "invalid.material", "{}");
	WriteBytes(test.root / "invalid.material.meta", "invalid");
	const auto before = Snapshot(test.root);
	test.RejectSaveAs(destination);
	Check(failureMessage.find("Catalog refresh failed") != std::string::npos, "Did not reach catalog refresh.");
	Check(Snapshot(test.root) == before, "Catalog failure left output files.");
	fs::remove(test.root / "invalid.material.meta");
	fs::remove(test.root / "invalid.material");
	Check(test.SaveAs(destination), "Could not retry after catalog rollback.");
	test.CheckPair(destination);
}

// Deny delete sharing until the workflow has reported all rollback failures.
void RollbackDiagnostics(Fixture& test)
{
	test.PrepareSaveAs();
	const auto original = Snapshot(test.root);
	const auto destination = test.root / "B.material";

	for (bool lockStaged : { true, false })
	{
		std::unique_ptr<void, decltype(&CloseHandle)> lock(nullptr, CloseHandle);
		fs::path locked;
		fs::path competitor;
		int step = 0;
		beforeMove = [&](const fs::path& from, const fs::path& to)
		{
			if (step == 0)
			{
				locked = lockStaged ? from : to;
			}

			const int failAt = lockStaged ? 0 : 2;

			if (step++ == failAt)
			{
				const HANDLE handle = CreateFileW(locked.c_str(), GENERIC_READ, FILE_SHARE_READ,
					nullptr, OPEN_EXISTING, 0, nullptr);
				Check(handle != INVALID_HANDLE_VALUE, "Could not lock the metadata.");
				lock.reset(handle);
				competitor = to;
				WriteBytes(to, "competitor");
			}
		};

		test.RejectSaveAs(destination);
		beforeMove = {};
		Check(lock && fs::exists(locked), "Expected a locked sidecar after rollback.");
		Check(diagnostics.find(locked.native()) != std::wstring::npos &&
			diagnostics.find(L"Win32 error 32") != std::wstring::npos,
			"Missing locked file path or sharing violation.");

		if (lockStaged)
		{
			Check(diagnostics.find(locked.parent_path().wstring() + L" (Win32 error 145)") != std::wstring::npos,
				"Missing non-empty staging directory diagnostic.");
		}

		lock.reset();
		fs::remove(locked);

		if (lockStaged)
		{
			fs::remove(locked.parent_path());
		}

		Check(ReadBytes(competitor) == "competitor", "Another writer's file was changed.");
		fs::remove(competitor);
		Check(Snapshot(test.root) == original, "Rollback left an unlocked file behind.");
	}
}
}

int main(int argc, char** argv)
{
	const std::pair<std::string_view, void (*)(Fixture&)> cases[] = {
		{ "FirstSave", FirstSave },
		{ "SaveAs", SaveAs },
		{ "SourceValidation", SourceValidation },
		{ "LongPaths", LongPaths },
		{ "Rollback", Rollback },
		{ "RollbackDiagnostics", RollbackDiagnostics }
	};

	try
	{
		Check(argc <= 2, "Expected at most one case name.");
		bool ran = false;

		for (const auto& [name, run] : cases)
		{
			if (argc == 2 && name != argv[1])
			{
				continue;
			}

			diagnostics.clear();
			Fixture test;
			test.Start();
			run(test);
			ran = true;
			std::cout << "PASS " << name << '\n';
		}

		Check(ran, "Unknown test case.");
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		std::cerr << failureMessage << '\n';
		std::wcerr << diagnostics;
		return 1;
	}
}
