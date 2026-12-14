#include <windows.h>
#include "RendererAssets/ShaderVariantCompiler.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <shellapi.h>
#include <shobjidl.h>
#include <memory>
#include <cwchar>
#include <stdexcept>
#include <utility>

#include "Core/EditorApp.h"
#include "Core/AssetCreationPath.h"
#include "Core/AssetFileWorkflow.h"
#include "Engine/Resource/BuiltinMeshAssets.h"
#include "ActorImprint/ActorImprintAssetWorkflow.h"
#include "Animation/AnimationClipAssetWorkflow.h"
#include "Engine/Core/ComPtr/ComPtr.h"
#include "Renderer/Win32WindowOutputDesc.h"
#include "Engine/Core/Path/ExecutablePath.h"
#include "Engine/Input/InputManager.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "ImGuizmo.h"
#include "backends/imgui_impl_win32.h"
#include "Core/EditorScene.h"
#include "Document/SceneEditorDocument.h"
#include "Document/ActorImprintEditorDocument.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Math/ValueValidation.h"
#include "Engine/Actor/ActorFactory.h"
#include "Engine/Actor/ActorTag.h"
#include "Engine/Component/Transform.h"
#include "Engine/Component/Camera.h"
#include "Engine/Component/MeshRenderer.h"
#include "Engine/Component/RectTransform.h"
#include "Engine/Component/SpotLightComponent.h"
#include "Engine/UI/Canvas.h"
#include "Engine/UI/UIRenderer.h"
#include "Engine/Scene/SceneLoader.h"
#include "Engine/Scene/SceneWriter.h"
#include "Engine/Core/Debug/Debug.h"
#include "Tools/BehaviorTemplateGenerator.h"
#include "Tools/ClassTemplateGenerator.h"
#include "Tools/ProjectBuilder.h"
#include "Engine/Scene/ComponentRegistry.h"
#include "Engine/Core/Path/PathManager.h"
#include "Engine/Core/String/StringEncoding.h"
#include "Command/RenameActorCommand.h"
#include "Command/ChangeActorTagCommand.h"
#include "Tag/TagManagementWorkflow.h"
#include "Command/CreateActorCommand.h"
#include "Command/DeleteActorCommand.h"
#include "Command/DeleteActorImprintInstanceCommand.h"
#include "Command/ReparentActorCommand.h"
#include "Command/AddComponentCommand.h"
#include "Command/RemoveComponentCommand.h"
#include "Command/ComponentPropertyEditCommand.h"
#include "Command/TransformEditCommand.h"
#include "Command/InstantiateActorImprintCommand.h"
#include "ActorImprint/ActorImprintEditingContext.h"
#include "UI/EditorTheme.h"
#include "Engine/Actor/ActorHierarchyActivity.h"
#include "Scene/SceneCloner.h"
#include "Scene/SceneAssetWorkflow.h"
#include "Engine/Project/ProjectSettings.h"

#pragma comment(lib, "winmm.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
	HWND hWnd,
	UINT msg,
	WPARAM wParam,
	LPARAM lParam);

static const int WINDOW_WIDTH  = 1920;
static const int WINDOW_HEIGHT = 1080;

static const std::filesystem::path SHADER_DIRECTORY = GetExecutableDirectory() / L"shaders";

namespace
{
#ifndef ENGINE_BUILD_CONFIGURATION
#error ENGINE_BUILD_CONFIGURATION must identify the Editor build configuration.
#endif

	constexpr const char* kBuildConfiguration = ENGINE_BUILD_CONFIGURATION;
	constexpr const char* kHotReloadScenePath = "build/_hotreload_temp.scene";

	bool BrowseAnimationClipDirectory(
		HWND owner,
		const AssetManager& assets,
		std::filesystem::path& directory,
		std::string& diagnostic)
	{
		namespace fs = std::filesystem;
		diagnostic.clear();

		try
		{
			const fs::path root = fs::path(assets.GetAssetRoot()).lexically_normal();
			fs::path initialDirectory;
			std::string ignored;

			if (!AssetCreationPath::ResolveDirectory(assets, directory, initialDirectory, ignored))
			{
				initialDirectory = root;
			}

			ComPtr<IFileOpenDialog> dialog;
			FILEOPENDIALOGOPTIONS options{};

			if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr,
					CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.GetAddressOf()))) ||
				FAILED(dialog->GetOptions(&options)) ||
				FAILED(dialog->SetOptions(options | FOS_PICKFOLDERS |
					FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR)))
			{
				diagnostic = "Could not open the folder picker.";
				return false;
			}

			ComPtr<IShellItem> initialFolder;

			if (SUCCEEDED(SHCreateItemFromParsingName(initialDirectory.c_str(), nullptr,
				IID_PPV_ARGS(initialFolder.GetAddressOf()))))
			{
				dialog->SetFolder(initialFolder.Get());
			}

			const HRESULT shown = dialog->Show(owner);

			if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED))
			{
				return false;
			}

			ComPtr<IShellItem> item;
			PWSTR selectedPath = nullptr;

			if (FAILED(shown) || FAILED(dialog->GetResult(item.GetAddressOf())) ||
				FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &selectedPath)))
			{
				diagnostic = "Could not get the selected folder.";
				return false;
			}

			const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(selectedPath, CoTaskMemFree);
			const fs::path selected = fs::path(path.get()).lexically_normal();
			auto part = selected.begin();

			for (const fs::path& rootPart : root)
			{
				if (rootPart.empty())
				{
					continue;
				}

				if (part == selected.end() || _wcsicmp(part->c_str(), rootPart.c_str()) != 0)
				{
					diagnostic = "Choose a folder below the asset root.";
					return false;
				}

				++part;
			}

			fs::path relative;

			for (; part != selected.end(); ++part)
			{
				relative /= *part;
			}

			if (relative.empty() || relative.lexically_normal() == ".")
			{
				diagnostic = "Choose a folder below the asset root.";
				return false;
			}

			fs::path resolved;

			if (!AssetCreationPath::ResolveDirectory(assets, relative, resolved, diagnostic))
			{
				return false;
			}

			directory = std::move(relative);
			return true;
		}
		catch (const std::exception& exception)
		{
			diagnostic = exception.what();
			return false;
		}
	}

	std::string GetGameCodeBuildPath(const char* fileName)
	{
		return "build/bin/" + std::string(kBuildConfiguration) + "/" + fileName;
	}

	// Temporary Scene View navigation tuning. These values intentionally live
	// outside EditorViewCamera so they can later move to editor preferences.
	constexpr float kLookRadiansPerPixel = 0.003f;
	constexpr float kOrbitRadiansPerPixel = 0.003f;
	constexpr float kPanDistanceScalePerPixel = 0.002f;
	constexpr float kDollyDistanceFractionPerStep = 0.12f;
	constexpr float kFastMoveMultiplier = 4.0f;
	constexpr float kMaximumPitchRadians = PI_DIV_2 - 0.01f;
	constexpr float kMinimumPivotDistance = 0.1f;
	constexpr float kFocusPadding = 1.2f;
	constexpr float kAssetRefreshIntervalSeconds = 0.5f;

}

bool EditorApp::Initialize()
{
	m_renderingStopped = false;
	m_documentWorkflow.SetSaveCallback(
		[this](EditorDocumentId id) { return SaveEditorDocument(id); });
	// Load the game code DLL at startup. This is needed to recognize GameCode-defined
	m_hGameCodeDll = LoadLibraryA("GameCode.dll");

	if (!m_hGameCodeDll)
	{
		DBG("EditorApp: Failed to load GameCode.dll (error %lu)", GetLastError());
	}
	else
	{
		DBG("EditorApp: GameCode.dll loaded successfully");
	}

	Window::InitDesc windowDesc{};
	windowDesc.className = L"101EngineEditorWindow";
	windowDesc.title = L"101Editor";
	windowDesc.clientWidth = WINDOW_WIDTH;
	windowDesc.clientHeight = WINDOW_HEIGHT;

	windowDesc.messageCallback = [this](
		HWND hwnd,
		UINT message,
		WPARAM wParam,
		LPARAM lParam,
		LRESULT& outResult)
		{
			if (message == WM_CLOSE)
			{
				if (!HandleWindowCloseRequest())
				{
					return false;
				}

				outResult = 0;
				return true;
			}

			// Handle file drop events
			if (message == WM_DROPFILES)
			{
				const auto handle = reinterpret_cast<HDROP>(wParam);
				try
				{
					// Store the drop point and dropped files for processing the asset import
					// in the rendering AssetBrowserPanel through callbacks.
					QueueExplorerDrop(handle);
				}
				catch (const std::exception& error)
				{
					DBG("EditorApp: Could not read dropped files: %s", error.what());
				}

				DragFinish(handle);
				outResult = 0;
				return true;
			}

			if (ImGui::GetCurrentContext() &&ImGui_ImplWin32_WndProcHandler(hwnd,message,wParam,lParam))
			{
				outResult = TRUE;
				return true;
			}

			InputManager::GetInstance().ProcessWindowMessage(message, wParam, lParam);

			switch (message)
			{
			case WM_KEYDOWN:
				if (wParam == VK_ESCAPE)
				{
					SendMessage(
						hwnd,
						WM_CLOSE,
						0,
						0);
				}

				break;
			}

			return false;
		};

	if (!m_window.Initialize(windowDesc))
	{
		DBG("EditorApp: Failed to initialize the main window.");
		return false;
	}

	PrepareInstance(); // Prepare instance

	if (!InitInstance())
	{
		return false;
	}

	InitImGui();	// Initialize ImGui

	std::string settingsError;

	if (!ProjectSettings::Load(PathManager::Resolve("project.101"), m_projectSettings, &settingsError))
	{
		m_operationDiagnostic = "Project settings could not be loaded: " + settingsError;
		m_openOperationDiagnosticPopup = true;
		NewScene();
	}
	else
	{
		for (const std::string& tag : m_projectSettings.GetUserTags())
		{
			if (TagRegistry::Get().RegisterUserTag(tag, nullptr, &settingsError))
			{
				continue;
			}

			m_operationDiagnostic = "Project Tags could not be registered: " + settingsError;
			m_openOperationDiagnosticPopup = true;
			break;
		}

		if (!settingsError.empty())
		{
			NewScene();
		}
		else if (!m_projectSettings.GetEditorStartupSceneGuid().IsValid() ||
				 !LoadScene(m_projectSettings.GetEditorStartupSceneGuid()))
		{
			if (m_projectSettings.GetEditorStartupSceneGuid().IsValid())
			{
				m_operationDiagnostic = "The configured Editor Startup Scene could not be loaded.";
				m_openOperationDiagnosticPopup = true;
			}

			NewScene();
		}
	}

	DragAcceptFiles(m_window.GetHandle(), TRUE);
	return true;
}

int EditorApp::Run()
{
	m_window.Show();

	MSG msg = {};
	DWORD dwExecLastTime;
	DWORD dwFPSLastTime;
	DWORD dwCurrentTime;
	DWORD dwFrameCount;

	timeBeginPeriod(1);
	dwExecLastTime = dwFPSLastTime = timeGetTime();
	dwCurrentTime = dwFrameCount = 0;

	do
	{
		if (PeekMessage(
			&msg,
			NULL,
			0,
			0,
			PM_REMOVE))
		{
			TranslateMessage(&msg);
			DispatchMessage(&msg);
		}
		else
		{
			dwCurrentTime = timeGetTime();

			if ((dwCurrentTime - dwFPSLastTime) >= 1000)
			{
				dwFPSLastTime = dwCurrentTime;
				dwFrameCount = 0;
			}

			if ((dwCurrentTime - dwExecLastTime) >= ((float)1000 / 60))
			{
				dwExecLastTime = dwCurrentTime;
				dwFrameCount++;

				if (m_window.IsMinimized())
				{
					m_timeManager.Update();
					continue;
				}

				if (!ApplyWindowResizeRequest())
				{
					continue;
				}

				// ImGui's NewFrame is called before Update so debug ImGui
				// windows can be drawn from within Update().
				ImGui_ImplWin32_NewFrame();
				ImGui::NewFrame();
				ImGuizmo::BeginFrame();

				float deltaTime = m_timeManager.GetDeltaTime();
				m_timeManager.Update();

				Update(deltaTime);

				if (m_renderingStopped)
				{
					// NewFrame already began, but RenderImGui was never called.
					// Close CPU bookkeeping without submitting any GPU work.
					ImGui::EndFrame();
					continue;
				}

				Render();

				InputManager::GetInstance().Copy();
			}
		}
	} while (msg.message != WM_QUIT);

	timeEndPeriod(1);

	if (m_renderingStopped)
	{
		return EXIT_FAILURE;
	}

	return static_cast<int>(msg.wParam);
}

void EditorApp::Terminate()
{
	if (const HWND hwnd = m_window.GetHandle())
	{
		DragAcceptFiles(hwnd, FALSE);
	}
	m_pendingExplorerDrops.clear();

	// Destroy the scene while the game code DLL is still loaded
	if (m_pPlaySceneManager)
	{
		m_pPlayScene = nullptr;
		m_pPlaySceneManager->Finalize();
		m_pPlaySceneManager.reset();
	}

	m_documentManager.Clear();

	m_pActorImprintSystem.reset();
	m_engineContext.pActorImprintSystem = nullptr;
	ComponentRegistry::Get().UnregisterAllGameComponents();

	if (m_hGameCodeDll)
	{
		FreeLibrary(m_hGameCodeDll);
		m_hGameCodeDll = nullptr;
	}

	// Terminate editor related resources
	ShutdownImGui();
	m_pAssetManager.reset();
	m_engineContext.pAssetManager = nullptr;
	m_editorRenderAssets.reset();
	m_renderAssets.reset();
	m_engineContext.pRenderAssets = nullptr;
	m_pRenderer.reset();
	m_engineContext.pRenderer = nullptr;
	m_window.Terminate();
}

bool EditorApp::ApplyWindowResizeRequest()
{
	Window::Size requested;

	if (!m_window.GetResizeRequest(requested))
	{
		return true;
	}

	if (!CheckRenderingResult(m_pRenderer->ResizeWindowOutput(m_windowOutput, requested.width, requested.height)))
	{
		return false;
	}

	m_window.CommitResize();
	return true;
}

void EditorApp::QueueExplorerDrop(HDROP handle)
{
	// Store the drop point and dropped files for processing
	// the asset import in the rendering AssetBrowserPanel through callbacks.

	POINT dropPoint{};

	if (!DragQueryPoint(handle, &dropPoint))
	{
		return;
	}

	AssetBrowserPanel::FileDrop drop;
	drop.x = static_cast<int>(dropPoint.x);
	drop.y = static_cast<int>(dropPoint.y);

	const UINT fileCount = DragQueryFileW(handle, 0xFFFFFFFF, nullptr, 0);
	drop.filePaths.reserve(fileCount);

	for (UINT i = 0; i < fileCount; ++i)
	{
		const UINT length = DragQueryFileW(handle, i, nullptr, 0);
		std::wstring filePath(length + 1, L'\0');

		if (length > 0 && DragQueryFileW(handle, i, filePath.data(), length + 1) == length)
		{
			filePath.resize(length);
			drop.filePaths.emplace_back(filePath);
		}
	}

	if (!drop.filePaths.empty())
	{
		// Store the drop for later importing in the AssetBrowserPanel.
		m_pendingExplorerDrops.push_back(std::move(drop));
	}
}

// Create a new scene with default settings
// (a single DefaultCamera actor tagged "MainCamera")
void EditorApp::NewScene()
{
	StopAllEditTransactions();
	auto scene = CreateDefaultScene();

	auto* document = static_cast<SceneEditorDocument*>(m_documentManager.FindFirst(EditorDocumentType::Scene));

	if (document)
	{
		document->ReplaceScene(std::move(scene), {}, true);
		m_documentManager.ActivateDocument(document);
	}
	else
	{
		auto newDocument = std::make_unique<SceneEditorDocument>(
			std::move(scene),
			std::string{},
			WINDOW_WIDTH,
			WINDOW_HEIGHT);
		newDocument->MarkDirty();
		m_documentManager.AddDocument(std::move(newDocument));
	}

	DBG("EditorApp: New scene created.");
}

// Load a scene from a file path
void EditorApp::LoadScene(const std::string& filePath)
{
	SceneLoadResult load = SceneLoader::LoadCandidate(filePath, m_engineContext);

	if (!load)
	{
		DBG(
			"EditorApp: Failed to load scene from %s at '%s': %s",
			filePath.c_str(),
			load.error.path.c_str(),
			load.error.message.c_str());
		return;
	}

	// Complete viewport-dependent state on the private candidate before the
	// editor publishes it or invalidates any state owned by the current Scene.
	ApplySceneRenderTargetSizeToScene(*load.scene);

	// Cancel ongoing editing transactions
	StopAllEditTransactions();

	auto* document = static_cast<SceneEditorDocument*>(m_documentManager.FindFirst(EditorDocumentType::Scene));

	if (document)
	{
		document->ReplaceScene(std::move(load.scene), filePath);
		m_documentManager.ActivateDocument(document);
	}
	else
	{
		m_documentManager.AddDocument(std::make_unique<SceneEditorDocument>(
			std::move(load.scene),
			filePath,
			WINDOW_WIDTH,
			WINDOW_HEIGHT));
	}

	DBG("EditorApp: Loaded scene from %s", filePath.c_str());
}

bool EditorApp::LoadScene(const Guid& sceneAssetGuid)
{
	if (!m_pAssetManager)
	{
		return false;
	}

	const AssetEntry* entry = m_pAssetManager->GetAssetEntry(sceneAssetGuid);

	if (!entry || entry->type != AssetType::Scene)
	{
		return false;
	}

	const std::string path = m_pAssetManager->GetAssetPath(sceneAssetGuid);
	SceneLoadResult load = SceneLoader::LoadCandidate(path, m_engineContext);

	if (!load)
	{
		return false;
	}

	ApplySceneRenderTargetSizeToScene(*load.scene);
	StopAllEditTransactions();
	auto* document = static_cast<SceneEditorDocument*>(m_documentManager.FindFirst(EditorDocumentType::Scene));

	if (document)
	{
		document->ReplaceScene(
			std::move(load.scene),
			path,
			false,
			sceneAssetGuid);
		m_documentManager.ActivateDocument(document);
	}
	else
	{
		m_documentManager.AddDocument(std::make_unique<SceneEditorDocument>(
			std::move(load.scene),
			path,
			WINDOW_WIDTH,
			WINDOW_HEIGHT,
			sceneAssetGuid));
	}

	m_assetBrowserPanel.SelectAsset(sceneAssetGuid);
	return true;
}

bool EditorApp::RequestCreateScene(
	const std::filesystem::path& relativeDirectory,
	std::string_view name)
{
	if (m_editorMode != EditorMode::Edit || !m_pAssetManager)
	{
		m_operationDiagnostic = "Scene creation is unavailable.";
		return false;
	}

	std::filesystem::path directory;

	if (!AssetCreationPath::ResolveDirectory(*m_pAssetManager, relativeDirectory, directory, m_operationDiagnostic))
	{
		return false;
	}

	m_pendingSceneDirectory = relativeDirectory;
	m_pendingSceneAction = PendingSceneAction::Create;
	m_pendingSceneName.assign(name);
	m_pendingSceneGuid = {};
	auto* document = m_documentManager.FindFirst(EditorDocumentType::Scene);

	if (!document)
	{
		return ExecutePendingSceneAction();
	}

	if (document->IsDirty())
	{
		m_documentDecisionDiagnostic.clear();
		m_openDocumentDecisionPopup = true;
		return true;
	}

	return ExecutePendingSceneAction();
}

bool EditorApp::RequestOpenScene(const Guid& sceneAssetGuid)
{
	if (!sceneAssetGuid.IsValid())
	{
		return false;
	}

	auto* current = static_cast<SceneEditorDocument*>(m_documentManager.FindFirst(EditorDocumentType::Scene));

	if (current && current->GetSourceAssetGuid() == sceneAssetGuid)
	{
		return m_documentManager.ActivateDocument(current);
	}

	m_pendingSceneAction = PendingSceneAction::Open;
	m_pendingSceneName.clear();
	m_pendingSceneDirectory.clear();
	m_pendingSceneGuid = sceneAssetGuid;

	if (!current)
	{
		return ExecutePendingSceneAction();
	}

	if (current->IsDirty())
	{
		m_documentDecisionDiagnostic.clear();
		m_openDocumentDecisionPopup = true;
		return true;
	}

	return ExecutePendingSceneAction();
}

bool EditorApp::ExecutePendingSceneAction()
{
	const PendingSceneAction action = m_pendingSceneAction;
	const std::string name = std::move(m_pendingSceneName);
	const std::filesystem::path relativeDirectory = std::move(m_pendingSceneDirectory);
	const Guid guid = m_pendingSceneGuid;
	m_pendingSceneAction = PendingSceneAction::None;
	m_pendingSceneName.clear();
	m_pendingSceneDirectory.clear();
	m_pendingSceneGuid = {};

	if (action == PendingSceneAction::Open)
	{
		return LoadScene(guid);
	}

	if (action != PendingSceneAction::Create)
	{
		return false;
	}

	auto scene = CreateDefaultScene();
	Guid createdGuid;
	std::string path;
	SceneAssetWorkflowError error;

	if (!SceneAssetWorkflow::Create(
		relativeDirectory,
		name,
		*scene,
		*m_pAssetManager,
		createdGuid,
		path,
		&error))
	{
		m_operationDiagnostic = error.message;
		m_openOperationDiagnosticPopup = true;
		return false;
	}

	auto* document = static_cast<SceneEditorDocument*>(m_documentManager.FindFirst(EditorDocumentType::Scene));

	if (document)
	{
		document->ReplaceScene(
			std::move(scene),
			path,
			false,
			createdGuid);
		m_documentManager.ActivateDocument(document);
	}
	else
	{
		m_documentManager.AddDocument(
			std::make_unique<SceneEditorDocument>(
				std::move(scene),
				path,
				WINDOW_WIDTH,
				WINDOW_HEIGHT,
				createdGuid));
	}

	RebuildAssetBrowserView();
	m_assetBrowserPanel.SelectAsset(createdGuid);
	return true;
}

// Hot reload: rebuild GameCode.dll and reload it without restarting the Editor.
//
// Order of operations matters for safety:
// 1. Save a snapshot of the current scene to disk (to preserve all actors and components).
// 2. Buld the GameCode.dll which is staged to a temporary file (GameCode.staged.dll).
// 3. Destroy the current runtime state (editor editing related, registered components factory, loaded DLL).
// 4. Promote the staged DLL to become the new active GameCode.dll (backing up the previous DLL).
// 5. Reconstruct the scene from the saved snapshot with the new GameCode.dll loaded.
// 6. Remove the previous GameCode DLL backup after a successful hot reload.
// If staging fails, the current scene and GameCode remain untouched. If committing
// the staged DLL fails, restore the previous DLL and reconstruct the scene snapshot.
void EditorApp::ReloadGameCode(bool reconfigure)
{
	DBG(
		"EditorApp: Starting %s GameCode hot reload%s.",
		kBuildConfiguration,
		reconfigure ? " with reconfigure" : "");

	// 1. Save a snapshot of the current scene to disk (to preserve all actors and components).
	if (!SaveHotReloadSnapshot())
	{
		DBG("EditorApp: Hot reload aborted because " "the scene snapshot could not be saved.");
		return;
	}

	// 2. Build the GameCode.dll which is staged to a temporary file (GameCode.staged.dll).
	if (!BuildStagedGameCode(reconfigure))
	{
		DBG("EditorApp: Staging build failed. " "The current scene and GameCode remain unchanged.");
		return;
	}

	// 3. Destroy the current runtime state (editor editing related, registered components factory, loaded DLL).
	if (!DestroyCurrentRuntimeState())
	{
		DBG("EditorApp: Failed to destroy the current " "GameCode runtime state.");

		// Restore the previous GameCode DLL and the scene from the snapshot

		if (!RestorePreviousGameCode())
		{
			DBG("EditorApp: Failed to recover the previous " "GameCode DLL after runtime destruction failure.");
			return;
		}

		if (!RestoreHotReloadSnapshot())
		{
			DBG("EditorApp: Failed to restore the scene after " "runtime destruction failure.");
		}

		return;
	}

	// 4. Promote the staged DLL to become the new active GameCode.dll (backing up the previous DLL).
	if (!PromoteStagedGameCode())
	{
		DBG("EditorApp: Failed to promote the staged " "GameCode DLL. Restoring the previous DLL.");

		// Restore the previous GameCode DLL and the scene from the snapshot

		if (!RestorePreviousGameCode())
		{
			DBG("EditorApp: Failed to restore the previous " "GameCode DLL. The snapshot remains on disk.");
			return;
		}

		if (!RestoreHotReloadSnapshot())
		{
			DBG("EditorApp: Failed to restore the scene " "using the previous GameCode DLL.");
		}

		return;
	}

	// 5. Reconstruct the scene from the saved snapshot with the new GameCode.dll loaded.
	if (!RestoreHotReloadSnapshot())
	{
		DBG("EditorApp: Scene restoration failed with " "the new GameCode DLL. Rolling back.");

		// Restore the previous GameCode DLL and the scene from the snapshot

		if (!RollbackGameCode())
		{
			DBG("EditorApp: Failed to roll back GameCode. " "The snapshot remains on disk.");
			return;
		}

		if (!RestoreHotReloadSnapshot())
		{
			DBG("EditorApp: Scene restoration also failed " "after restoring the previous GameCode DLL.");
		}

		return;
	}

	// 6. Remove the previous GameCode DLL backup after a successful hot reload.
	RemovePreviousGameCodeBackup();

	DBG("EditorApp: GameCode hot reload completed.");
}

bool EditorApp::SaveHotReloadSnapshot()
{
	SceneBase* editScene = GetEditScene();

	if (!editScene)
	{// In case of empty scene
		DBG("EditorApp: ReloadGameCode - no active scene, aborting.");
		return false;
	}

	if (!SceneWriter::SaveScene(kHotReloadScenePath, editScene))
	{// In case of save failure
		DBG("EditorApp: ReloadGameCode - failed to save scene snapshot, aborting reload.");
		return false;
	}

	return true;
}

bool EditorApp::BuildStagedGameCode(bool reconfigure)
{
	if (reconfigure)
	{
		if (!ProjectBuilder::Reconfigure())
		{
			DBG("EditorApp: ReloadGameCode - reconfigure failed, aborting reload.");
			return false;
		}
	}

	return ProjectBuilder::BuildGameCodeForHotReload(kBuildConfiguration);
}

bool EditorApp::DestroyCurrentRuntimeState()
{
	StopAllEditTransactions();

	if (m_pPlaySceneManager)
	{
		m_pPlayScene = nullptr;
		m_pPlaySceneManager->Finalize();
		m_pPlaySceneManager.reset();
	}

	m_documentManager.ReleaseWorkingScenesForRuntimeReload();

	// Resolved type information must not survive unloading its Component DLL.
	m_pActorImprintSystem->Clear();
	ComponentRegistry::Get().UnregisterAllGameComponents();

	if (!m_hGameCodeDll)
	{
		DBG("EditorApp::DestroyCurrentRuntimeState: " "No GameCode DLL is loaded.");
		return true;
	}

	if (!FreeLibrary(m_hGameCodeDll))
	{
		DBG( "EditorApp::DestroyCurrentRuntimeState: " "FreeLibrary failed with error %lu.", GetLastError());
		return false;
	}

	m_hGameCodeDll = nullptr;
	return true;
}

bool EditorApp::PromoteStagedGameCode()
{
	// Replace the active GameCode.dll with the newly built one, while keeping a backup of the previous version.
	namespace fs = std::filesystem;

	const fs::path activeDll = PathManager::Resolve(GetGameCodeBuildPath("GameCode.dll"));
	const fs::path stagedDll = PathManager::Resolve(GetGameCodeBuildPath("GameCode.staged.dll"));
	const fs::path previousDll = PathManager::Resolve(GetGameCodeBuildPath("GameCode.previous.dll"));

	// Check if the newly built staged DLL exists before attempting to promote it
	if (!fs::exists(stagedDll))
	{
		DBG("EditorApp::PromoteStagedGameCode: " "The staged DLL does not exist.");
		return false;
	}

	std::error_code error;

	// Remove the previous backup DLL before backup the current active DLL
	fs::remove(previousDll, error);

	if (error)
	{
		DBG("Failed to back up GameCode.dll.");
		return false;
	}

	error.clear();

	// Back up the current active DLL to GameCode.previous.dll
	if (fs::exists(activeDll))
	{
		fs::rename(activeDll, previousDll, error);

		if (error)
		{
			DBG("EditorApp::PromoteStagedGameCode: " "Failed to back up the active DLL: %s", error.message().c_str());
			return false;
		}
	}

	// Rename the staged DLL to become the new active DLL
	error.clear();
	fs::rename(stagedDll, activeDll, error);

	if (error)
	{
		DBG("EditorApp::PromoteStagedGameCode: " "Failed to promote the staged DLL: %s", error.message().c_str());
		return false;
	}

	// Load the newly promoted GameCode.dll into the editor process
	m_hGameCodeDll = LoadLibraryA(activeDll.string().c_str());

	// Check if the LoadLibrary call succeeded
	if (!m_hGameCodeDll)
	{
		DBG("EditorApp::PromoteStagedGameCode: " "LoadLibrary failed with error %lu.", GetLastError());
		return false;
	}

	DBG("EditorApp::PromoteStagedGameCode: " "The staged DLL was promoted successfully.");
	return true;
}

bool EditorApp::RestorePreviousGameCode()
{
	namespace fs = std::filesystem;

	const fs::path activePath = PathManager::Resolve(GetGameCodeBuildPath("GameCode.dll"));
	const fs::path previousPath = PathManager::Resolve(GetGameCodeBuildPath("GameCode.previous.dll"));

	// Remove registration after failing to load the previous DLL
	m_pActorImprintSystem->Clear();
	ComponentRegistry::Get().UnregisterAllGameComponents();

	// Free the current failed GameCode.dll if it is still loaded
	if (m_hGameCodeDll)
	{
		if (!FreeLibrary(m_hGameCodeDll))
		{
			DBG("EditorApp::RestorePreviousGameCode: " "Failed to unload the current DLL.");
			return false;
		}

		m_hGameCodeDll = nullptr;
	}

	std::error_code error;

	// Replace the active DLL with the previous DLL if it exists
	if (fs::exists(previousPath))
	{
		fs::remove(activePath, error);

		if (error)
		{
			DBG("EditorApp::RestorePreviousGameCode: "
				"Failed to remove the failed active DLL: %s",
				error.message().c_str());
			return false;
		}

		error.clear();
		fs::rename(previousPath, activePath, error);

		if (error)
		{
			DBG("EditorApp::RestorePreviousGameCode: "
				"Failed to restore the previous DLL: %s",
				error.message().c_str());
			return false;
		}
	}

	if (!fs::exists(activePath))
	{
		DBG("EditorApp::RestorePreviousGameCode: " "No active or previous DLL exists.");
		return false;
	}

	// Rollback to the previous GameCode.dll
	m_hGameCodeDll = LoadLibraryA(activePath.string().c_str());

	if (!m_hGameCodeDll)
	{
		DBG("EditorApp::RestorePreviousGameCode: " "LoadLibrary failed with error %lu.", GetLastError());
		return false;
	}

	return true;
}

bool EditorApp::RollbackGameCode()
{
	m_pActorImprintSystem->Clear();
	ComponentRegistry::Get().UnregisterAllGameComponents();

	if (m_hGameCodeDll)
	{
		if (!FreeLibrary(m_hGameCodeDll))
		{
			DBG("EditorApp::RollbackGameCode: " "Failed to unload the new GameCode DLL.");
			return false;
		}

		m_hGameCodeDll = nullptr;
	}

	return RestorePreviousGameCode();
}

bool EditorApp::RestoreHotReloadSnapshot()
{
	SceneLoadOptions options
	{
		// Ignore unknown properties of component to accept changes
		// in GameCode component definitions after hot reload.
	   .unknownComponentPropertyPolicy = UnknownPropertyPolicy::Ignore,
	};

	// Load scene temporary to check if the loading is successful before publishing it to the editor document.
	SceneLoadResult load = SceneLoader::LoadCandidate(
		kHotReloadScenePath,
		m_engineContext,
		options);

	if (!load)
	{// In case of failure
		DBG(
			"EditorApp::RestoreHotReloadSnapshot: Failed at '%s': %s",
			load.error.path.c_str(),
			load.error.message.c_str());
		return false;
	}

	// Complete caller-owned viewport state before publishing the restored candidate.
	ApplySceneRenderTargetSizeToScene(*load.scene);

	auto* document = static_cast<SceneEditorDocument*>(m_documentManager.FindFirst(EditorDocumentType::Scene));

	if (!document)
	{
		return false;
	}

	const bool wasDirty = document->IsDirty();
	document->ReplaceScene(std::move(load.scene), document->GetFilePath(), wasDirty);
	m_documentManager.ActivateDocument(document);

	return true;

}

void EditorApp::RemovePreviousGameCodeBackup()
{
	namespace fs = std::filesystem;

	const fs::path previousPath = PathManager::Resolve(GetGameCodeBuildPath("GameCode.previous.dll"));

	std::error_code error;
	fs::remove(previousPath, error);

	if (error)
	{
		DBG("EditorApp::RemovePreviousGameCodeBackup: "
			"Failed to remove the previous DLL: %s",
			error.message().c_str());
	}
}

void EditorApp::DeleteScript(const std::string& name)
{
	namespace fs = std::filesystem;

	// Construct the paths for the header and source files
	std::string baseDir = PathManager::Resolve("Game/GameCode/");
	std::string headerPath = baseDir + name + ".h";
	std::string sorthePath = baseDir + name + ".cpp";

	bool deletedAny = false;

	// Delete the header file if it exists
	if (fs::exists(headerPath))
	{
		fs::remove(headerPath);
		DBG("EditorApp: Deleted script header %s", headerPath.c_str());
		deletedAny = true;
	}

	// Delete the source file if it exists
	if (fs::exists(sorthePath))
	{
		fs::remove(sorthePath);
		DBG("EditorApp: Deleted script source %s", sorthePath.c_str());
		deletedAny = true;
	}

	// If neither file was found, log a message and return(Don't attempt to rebuild the project)
	if (!deletedAny)
	{
		DBG("EditorApp: No files found for script '%s'", name.c_str());
		return;
	}

	// Reconfigure and rebuild the project to reflect the deletion of the script files
	ReloadGameCode(true);
}

void EditorApp::EnterPlayMode()
{
	if (m_editorMode == EditorMode::Play)
	{
		DBG("EditorApp: Already in Play mode.");
		return;
	}

	IEditorDocument* document = GetActiveEditDocument();
	SceneBase* editScene = document ? document->GetWorkingScene() : nullptr;

	if (!document || !document->CanEnterPlay() || !editScene)
	{
		DBG("EditorApp: No active scene to enter Play mode.");
		return;
	}

	// Stop any ongoing editing transactions before switching to Play Mode
	StopAllEditTransactions();

	// Clone editor scene to create a separate runtime scene for Play Mode
	std::unique_ptr<SceneBase> playScene = SceneCloner::Clone(editScene, m_engineContext);

	if (!playScene)
	{
		DBG("EditorApp: Failed to clone scene for Play mode.");
		return;
	}

	// Resize the scene render targets to the fixed resolution for Play Mode
	if (!CheckRenderingResult(m_editorRenderAssets->Resize(PLAY_VIEWPORT_WIDTH, PLAY_VIEWPORT_HEIGHT)))
	{
		DBG("EditorApp: Failed to resize scene render targets for Play mode.");
		playScene->Finalize();
		return;
	}

	// Apply the render target size to viewport-dependent elements
	// in the Play scene, such as Screen-Space UI layout.
	ApplySceneRenderTargetSizeToScene(*playScene);

	// Keep the unsaved Edit Scene clone for the first Play Scene. SceneManager
	// owns it so Behavior::ChangeScene can load subsequent Scene assets.
	m_pPlaySceneManager = std::make_unique<SceneManager>();
	m_pPlaySceneManager->SetViewportSize(PLAY_VIEWPORT_WIDTH, PLAY_VIEWPORT_HEIGHT);
	m_pPlaySceneManager->RegisterScene("EditorPlay", std::move(playScene));
	m_pPlaySceneManager->SetInitialScene("EditorPlay");
	m_pPlaySceneManager->Initialize(m_engineContext);
	m_pPlayScene = m_pPlaySceneManager->GetCurrentScene();

	if (!m_pPlayScene)
	{
		m_pPlaySceneManager->Finalize();
		m_pPlaySceneManager.reset();
		return;
	}

	// Switch to Play Mode
	m_editorMode = EditorMode::Play;
}

void EditorApp::ExitPlayMode()
{
	if (m_pPlayScene == nullptr)
	{
		DBG("EditorApp: No active Play scene to exit from.");
		m_editorMode = EditorMode::Edit;

		if (EditorSelection* selection = GetActiveSelection())
		{
			selection->Clear();
		}

		return;
	}

	if (m_editorMode != EditorMode::Play)
	{
		DBG("EditorApp: Not in Play mode.");
		return;
	}

	// Stop any ongoing editing transactions before switching back to Edit Mode
	StopAllEditTransactions();

	// Get selected actor GUID before destroying the play scene
	// to check if the selected actor is still valid in the edit scene after exiting Play Mode
	EditorSelection* selection = GetActiveSelection();
	const Guid selectedActorId = selection ? selection->GetSelectedActorGuid() : Guid{};

	// Destroy the Play Scene before returning to the Edit Scene.
	m_pPlayScene = nullptr;
	m_pPlaySceneManager->Finalize();
	m_pPlaySceneManager.reset();

	// Switch back to Edit Mode
	m_editorMode = EditorMode::Edit;

	// Apply the current viewport size to the edit scene to ensure proper camera settings
	const ImVec2 viewportSize = m_sceneViewPanel.GetViewportSize();

	const UINT width = static_cast<UINT>(viewportSize.x);
	const UINT height = static_cast<UINT>(viewportSize.y);

	if (width > 0 && height > 0)
	{
		if (!CheckRenderingResult(m_editorRenderAssets->Resize(width, height)))
		{
			DBG("EditorApp: Failed to resize scene render targets.");
			// Color may already have changed. No Camera/layout success state
			// may be published after this failure, even while WM_QUIT is pending.
			return;
		}

		if (m_editorRenderAssets)
		{
			const UINT actualWidth = m_editorRenderAssets->Width();
			const UINT actualHeight = m_editorRenderAssets->Height();

			EditorViewportContext* viewport = GetActiveViewportContext();

			if (!viewport)
			{
				return;
			}

			Camera& editorCamera = viewport->GetSceneCamera().GetCamera();
			CameraLens lens = editorCamera.GetCameraLens();
			lens.width = static_cast<float>(actualWidth);
			lens.height = static_cast<float>(actualHeight);
			editorCamera.SetCameraLens(lens);

			SceneBase* editScene = GetEditScene();

			if (editScene)
			{
				ApplySceneRenderTargetSizeToScene(*editScene);
			}
		}
	}

	// Check if the selected Actor is still valid in the edit scene, if not clear the selection
	if (selectedActorId.IsValid())
	{
		SceneBase* editScene = GetEditScene();
		Actor* selectedActor = editScene ? editScene->ResolveActor(selectedActorId) : nullptr;

		if (selectedActor)
		{
			if (selection)
			{
				selection->SelectActor(selectedActorId);
			}
		}
		else
		{ // In case of the selected actor is no longer valid in the edit scene or the edit scene is null
			StopAllEditTransactions();

			if (selection)
			{
				selection->Clear();
			}
		}
	}
}

void EditorApp::ApplyPendingModeTransition()
{
	const EditorModeTransition transition = m_pendingModeTransition;
	m_pendingModeTransition = EditorModeTransition::None;

	switch (transition)
	{
	case EditorModeTransition::EnterPlay:
		EnterPlayMode();
		break;

	case EditorModeTransition::ExitPlay:
		ExitPlayMode();
		break;

	case EditorModeTransition::None:
		break;
	}
}

void EditorApp::PrepareInstance()
{
	m_pRenderer = std::make_unique<rendering::Renderer>();
	m_renderAssets = std::make_unique<RenderAssetResources>();
	m_pAssetManager = std::make_unique<AssetManager>();
	m_pActorImprintSystem = std::make_unique<ActorImprintSystem>(*m_pAssetManager);
	m_engineContext.pRenderer = m_pRenderer.get();
	m_engineContext.pRenderAssets = m_renderAssets.get();
	m_engineContext.pAssetManager = m_pAssetManager.get();
	m_engineContext.pActorImprintSystem = m_pActorImprintSystem.get();
}

std::unique_ptr<SceneBase> EditorApp::CreateDefaultScene()
{
	auto scene = std::make_unique<EditorScene>();
	scene->Initialize(m_engineContext);

	Actor::InitDesc cameraDesc;
	cameraDesc.name = "DefaultCamera";
	cameraDesc.tag = ActorTags::MainCamera;
	auto cameraActorOwned = ActorFactory::CreateActor(ActorType::Camera, cameraDesc);
	cameraActorOwned->GetComponentByClass<Transform>()->SetParams(
		Transform::ParamDesc{.localPosition = {0, 0, -5}});

	auto* camera = cameraActorOwned->GetComponentByClass<Camera>();
	camera->SetParams(Camera::ParamDesc{.window_width = WINDOW_WIDTH, .window_height = WINDOW_HEIGHT});

	scene->AddRootActor(std::move(cameraActorOwned));
	scene->GetCameraSystem()->SetMainCamera(camera);

	ApplySceneRenderTargetSizeToScene(*scene);
	return scene;
}

bool EditorApp::InitInstance()
{
	rendering::RendererConfiguration configuration;
	configuration.shaderVariantBytecode =
		rendering::assets::MakeShaderVariantCompiler(SHADER_DIRECTORY.parent_path() / "Cache" / "ShaderVariants");

#ifdef _DEBUG
	configuration.enableDebugLayer = true;
#endif

	// Initialize the renderer with the specified configuration and check for success
	if (!CheckRenderingResult(m_pRenderer->Initialize(configuration)))
	{
		return false;
	}

	// Create output for the window.
	rendering::Win32WindowOutputDesc outputDescription;
	outputDescription.window = m_window.GetHandle();
	outputDescription.width = WINDOW_WIDTH;
	outputDescription.height = WINDOW_HEIGHT;
	const auto output = m_pRenderer->CreateWindowOutput(outputDescription);

	if (!CheckRenderingResult(output.status))
	{
		return false;
	}

	m_windowOutput = output.handle;	// Store the window output handle for later use

	// Prepare the render assets for the editor, including shaders and other resources.
	if (!m_renderAssets->Initialize(*m_pRenderer, SHADER_DIRECTORY))
	{
		return false;
	}

	// Initialize the editor-specific render assets, which may include additional 
	// shaders or resources needed for the editor UI and scene rendering or debugging tools.
	m_editorRenderAssets = std::make_unique<EditorRenderAssets>(*m_pRenderer);

	if (!CheckRenderingResult(m_editorRenderAssets->Initialize(SHADER_DIRECTORY)))
	{
		return false;
	}

	if (!m_pAssetManager->Initialize(
		PathManager::Resolve("asset"),
		m_pRenderer.get(),
		m_renderAssets.get()))
	{
		return false;
	}

	// Rebuild the asset browser view to reflect the current state of the asset manager
	RebuildAssetBrowserView();

	m_inputManager.Initialize();
	return true;
}

void EditorApp::InitImGui()
{
	//--------------------------------------------------------------
	// Initialize ImGui context
	//--------------------------------------------------------------
	IMGUI_CHECKVERSION();

	//--------------------------------------------------------------
	// Apply custom editor theme
	//--------------------------------------------------------------
	ImGui::CreateContext();

	EditorTheme::ApplyStyle();

	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	io.ConfigDpiScaleFonts = true;

	// 
	namespace fs = std::filesystem;
	const fs::path iniPath = PathManager::ResolveW("Saved/Editor/imgui.ini");
	std::error_code directoryError;
	fs::create_directories(iniPath.parent_path(), directoryError);

	if (directoryError)
	{
		DBG("EditorApp: Failed to create ImGui settings directory: %s", directoryError.message().c_str());
	}

	m_imguiIniPath = StringEncoding::WideToUtf8(iniPath.wstring());

	if (m_imguiIniPath.empty())
	{
		DBG("EditorApp: Failed to convert the ImGui settings path to UTF-8.");
	}

	m_shouldBuildDefaultDockLayout = !fs::exists(iniPath);
	io.IniFilename = m_imguiIniPath.empty() ? nullptr : m_imguiIniPath.c_str();

	//--------------------------------------------------------------
	// Load custom font for the editor
	//--------------------------------------------------------------
	EditorFontConfig fontConfig;
	fontConfig.filePath = "C:/Windows/Fonts/Meiryo.ttc";
	fontConfig.sizePixels = 18.0f;
	fontConfig.fontIndex = 0;

	EditorTheme::LoadFont(io, fontConfig);

	//--------------------------------------------------------------
	// Initialize ImGui for Win32 and Scene rendering
	//--------------------------------------------------------------
	ImGui_ImplWin32_Init(m_window.GetHandle());

	io.BackendRendererName = "101Engine.Renderer";
	io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
	io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
	m_imguiAdapter = std::make_unique<rendering::editor::EditorImGuiAdapter>(*m_pRenderer);

	// Initialize the resources for the scene rendering.
	if (!CheckRenderingResult(m_imguiAdapter->Initialize(SHADER_DIRECTORY)))
	{
		throw std::runtime_error("Editor ImGui adapter initialization failed.");
	}

	if (!CheckRenderingResult(m_imguiAdapter->RegisterImage(m_editorRenderAssets->SceneColor(), m_sceneImage)))
	{
		throw std::runtime_error("Scene image registration failed.");
	}

	io.Fonts->Build();
}

void EditorApp::Update(float deltaTime)
{
	InputManager::GetInstance().Update();

	// Apply mode transitions before command recording begins. Toolbar callbacks
	// run while ImGui is being rendered and must not resize GPU resources directly.
	ApplyPendingModeTransition();

	if (m_renderingStopped)
	{
		return;
	}

	// Handle any pending resize requests for the scene view panel
	ApplySceneViewResizeRequest();

	if (m_renderingStopped)
	{
		return;
	}

	SceneBase* activeScene = GetActiveScene();

	// Advance gameplay only in Play Mode.
	// Edit Mode synchronizes editor-visible scene state without running gameplay callbacks.
	if (activeScene)
	{
		if (m_editorMode == EditorMode::Play)
		{
			m_pPlaySceneManager->PreUpdate(deltaTime);
			m_pPlaySceneManager->Update(deltaTime);
			m_pPlayScene = m_pPlaySceneManager->GetCurrentScene();
			m_pPlaySceneManager->LateUpdate(deltaTime);
		}
		else
		{
			activeScene->EditorUpdate(deltaTime);
		}
	}

	// Reflesh the asset catalog if it is requested.
	RefreshAssetCatalog();

	if (m_editorMode == EditorMode::Edit)
	{
		ProcessActorImprintAssetChanges();
	}

	activeScene = GetActiveScene();


}

void EditorApp::RefreshAssetCatalog()
{
	if (!m_pAssetManager)
	{
		return;
	}

	if (m_editorMode != EditorMode::Edit)
	{
		return;
	}

	m_assetRefreshRequested = false;

	AssetCatalogError error;

	// Refresh the asset catalog and handle any errors that occur during the process.
	if (!m_pAssetManager->Refresh(&error))
	{
		const std::string diagnostic =
			"Asset catalog refresh failed at '" +
			error.path + "': " + error.message;

		m_assetBrowserPanel.SetDiagnostic(diagnostic);
		DBG("EditorApp: %s", diagnostic.c_str());
		return;
	}

	// Rebuild the asset browser view to reflect the updated asset catalog.
	RebuildAssetBrowserView();
}
bool EditorApp::HasActiveEditTransaction() const
{
	return m_inspectorPanel.HasActiveEdit() ||
		m_transformEditTransaction.has_value() ||
		m_rectTransformEditTransaction.has_value();
}

bool EditorApp::ProcessActorImprintAssetChanges(const Guid* requiredAsset)
{
	if (!m_pAssetManager || !m_pActorImprintSystem ||
		m_editorMode != EditorMode::Edit || HasActiveEditTransaction())
	{
		if (requiredAsset)
		{
			DBG("ActorImprint reload cannot run while the Editor is busy.");
		}

		return requiredAsset == nullptr;
	}

	auto changes = m_pAssetManager->TakePendingChanges();
	bool observedRequiredAsset = requiredAsset == nullptr;
	bool requiredAssetSucceeded = requiredAsset == nullptr;

	for (const AssetChange& change : changes)
	{
		const bool isRequired = requiredAsset && change.guid == *requiredAsset;

		if (isRequired)
		{
			observedRequiredAsset = true;
		}

		const ActorImprintHandle loaded = m_pActorImprintSystem->FindHandle(change.guid);

		if (change.type != AssetType::ActorImprint && loaded.IsNull())
		{
			if (isRequired)
			{
				DBG("Saved ActorImprint change was not reloadable.");
			}

			continue;
		}

		ActorImprintReloadResult result = m_documentManager.ReloadActorImprint(*m_pActorImprintSystem, change);

		if (result.status == ActorImprintReloadStatus::Failed)
		{
			continue;
		}

		if (result.status == ActorImprintReloadStatus::Missing)
		{
			DBG("ActorImprint %s is missing; its loaded definition and Instances were retained.",
				change.guid.ToString().c_str());
			continue;
		}

		if (isRequired && (result.status == ActorImprintReloadStatus::Reloaded ||
							  result.status == ActorImprintReloadStatus::NoChange))
		{
			requiredAssetSucceeded = true;
		}

		if (result.status != ActorImprintReloadStatus::Reloaded)
		{
			continue;
		}

		result.FinalizeRetiredScenes();
	}

	if (requiredAsset && !observedRequiredAsset)
	{
		DBG("Saved ActorImprint did not publish a reload notification.");
	}

	return observedRequiredAsset && requiredAssetSucceeded;
}

bool EditorApp::SaveEditorDocument(EditorDocumentId id)
{
	IEditorDocument* document = m_documentManager.FindDocument(id);

	if (!document)
	{
		return false;
	}

	StopAllEditTransactions();

	if (document->GetType() != EditorDocumentType::ActorImprint)
	{
		return document->Save();
	}

	auto* imprintDocument = static_cast<ActorImprintEditorDocument*>(document);

	if (!imprintDocument->PrepareSave())
	{
		return false;
	}

	const Guid assetGuid = imprintDocument->GetSourceAssetGuid();

	if (!ProcessActorImprintAssetChanges(&assetGuid))
	{
		imprintDocument->GetEditingContext()->RollbackPendingSave();
		document->MarkDirty();
		return false;
	}

	imprintDocument->CommitPreparedSave();
	return true;
}

void EditorApp::Render()
{
	if (m_renderingStopped)
	{
		return;
	}

	m_nextPickingImage.reset();

	// Panels may activate/close a document. Extract only after those changes,
	// so submitted values never borrow a document destroyed during ImGui work.
	RenderImGui();

	m_displayedPickingImage.reset();

	if (m_renderingStopped)
	{
		// ImGui::Render has closed the CPU frame. Discard its DrawData rather
		// than starting resource resolution after a fatal preparation failure.
		return;
	}

	SceneBase* activeScene = GetActiveScene();

	rendering::FrameRenderData frame;
	frame.time = static_cast<float>(timeGetTime()) / 1000.0f;

	// Get the render target output for the scene color from the editor render assets.
	rendering::ViewOutput sceneOutput = m_editorRenderAssets->SceneColor();

	if (activeScene)
	{
		if (m_editorMode == EditorMode::Play)
		{
			// Use original scene output for Play Mode, as the editor viewport is not used in this mode.
			if (!CheckRenderingResult(activeScene->AppendRenderData(frame, sceneOutput)))
			{
				return;
			}
		}
		else
		{
			// Construct FrameRenderData for the editor viewport,
			// including the scene and any editor-specific overlays.
			if (!CheckRenderingResult(AppendEditorViewport(frame, activeScene)))
			{
				return;
			}
		}
	}

	if (m_renderingStopped)
	{
		// Selection preparation can fail after ordinary Scene extraction.
		// A partly built CPU Frame is safe to discard before Submit.
		return;
	}

	// If there are no views in the frame, create a default
	// background overlay view to ensure something is rendered.
	if (frame.views.empty())
	{
		rendering::RenderView background;
		background.id = 2;
		background.output = sceneOutput;
		background.kind = rendering::ViewKind::Overlay;
		frame.views.push_back(background);
	}

	// View for rendering ImGui overlays on top of the scene and editor UI.
	rendering::RenderView editor;
	editor.id = 100;
	editor.output = m_windowOutput;				// Back buffer for the window output, not the scene render target.
	editor.kind = rendering::ViewKind::Overlay;	// Screen Overlay for ImGui rendering (Scene has already been rendered to viewport).
	frame.views.push_back(editor);

	// Append ImGui draw data to the frame for rendering.
	if (!CheckRenderingResult(m_imguiAdapter->Append(*ImGui::GetDrawData(), editor.id, frame)))
	{
		return;
	}

	// Submit the frame render data to the renderer for processing and rendering.
	if (!CheckRenderingResult(m_pRenderer->SubmitFrameRenderData(std::move(frame))))
	{
		CancelViewportPick();
		return;
	}

	// Render the frame and check the result for any diagnostics or errors.
	const auto result = m_pRenderer->Render();

	// If the rendering result is successful and the render disposition indicates
	// that the frame was processed, apply any viewport picking logic.
	if (CheckRenderingResult(result.status) && result.disposition == rendering::RenderDisposition::Processed)
	{
		ApplyViewportPick();

		if (m_nextPickingImage)
		{
			const auto source = m_nextPickingImage->sourceView;
			const bool incomplete =
				std::any_of(
					result.diagnostics.begin(), result.diagnostics.end(),
					[source](const rendering::DrawDiagnostic& diagnostic)
					{
						return diagnostic.viewId == source || diagnostic.viewId == EditorRenderAssets::PickingPassId;
					});

			if (!incomplete)
			{
				m_displayedPickingImage = std::move(m_nextPickingImage);
			}
		}
	}
	else
	{
		CancelViewportPick();
	}

	// Log any diagnostics from the rendering process for debugging purposes.
	for (const auto& diagnostic : result.diagnostics)
	{
		DBG("Editor draw: %s", diagnostic.message.c_str());
	}
}

rendering::Result EditorApp::AppendEditorViewport(rendering::FrameRenderData& frame, SceneBase* activeScene)
{
	EditorViewportContext* viewport = GetActiveViewportContext();

	if (!viewport || !activeScene)
	{
		return {};
	}

	// Change the render policy based on whether the viewport is in Canvas mode or not.
	const bool canvasPreview = viewport->GetViewMode() == EditorViewportMode::Canvas;

	RenderViewPolicy policy;
	policy.canvasPreview = canvasPreview;

	Canvas* editingCanvas = nullptr;

	if (canvasPreview)
	{// For canvas preview.
		auto& canvasContext = viewport->GetCanvasEditContext();
		editingCanvas = canvasContext.ResolveCanvas(*activeScene);

		if (!editingCanvas)
		{
			EditorSelection* selection = GetActiveSelection();
			Actor* actor = selection ? selection->ResolveActor(activeScene) : nullptr;

			if (canvasContext.OpenFromActor(actor))
			{
				editingCanvas = canvasContext.ResolveCanvas(*activeScene);
			}
		}

		SyncCanvasViewNavigation(editingCanvas);
		policy.canvasViewRoot = editingCanvas;
		policy.renderSpaceFilter = editingCanvas ? RenderSpaceFilter::All : RenderSpaceFilter::ScreenOnly;
	}
	else
	{// For normal 3D scene view.
		policy.renderSpaceFilter = RenderSpaceFilter::WorldOnly;
	}

	const CameraInfo camera = BuildViewportCameraInfo(m_editorRenderAssets->Width(), m_editorRenderAssets->Height());
	
	// Get the render target output for the scene color from the editor render assets.
	rendering::ViewOutput output = m_editorRenderAssets->SceneColor();

	auto appended = activeScene->AppendRenderData(frame, output, &camera, policy);

	if (!appended.IsSuccess())
	{
		return {};
	}

	// Append the selected actor to the frame render data for visualizing outline in the editor viewport.
	EditorSelection* selection = GetActiveSelection();
	const rendering::ViewId sourceView = canvasPreview ? 2 : 1;

	PickingImage image;
	image.document = m_documentManager.GetActiveDocumentId();
	image.mode = viewport->GetViewMode();

	if (editingCanvas && editingCanvas->GetOwner())
	{
		image.canvas = editingCanvas->GetOwner()->GetGuid();
	}

	image.sourceView = sourceView;
	auto picking = m_pRenderer->GetRenderTargetTextureInfo(m_editorRenderAssets->PickingTarget(), image.output);

	if (picking.IsSuccess())
	{
		picking = 
			m_editorRenderAssets->AppendPicking(
				frame,
				activeScene->GetRenderSystem()->GetExtractedObjects(),
				sourceView,
				canvasPreview,
				image.actors);
	}

	if (picking.IsSuccess())
	{
		m_nextPickingImage = std::move(image);
	}
	else if (picking.failureKind != rendering::FailureKind::General)
	{
		return picking;
	}
	else
	{
		DBG("EditorApp::AppendEditorViewport: Failed to append picking render data.");
	}

	if (selection)
	{
		// Append the selected actor to the frame render data for visualizing outline in the editor viewport.
		auto mask = m_editorRenderAssets->AppendSelection(
			frame,
			*activeScene,
			selection->GetSelectedActorGuid(),
			sourceView,
			canvasPreview);

		if (!mask.IsSuccess())
		{
			return mask;
		}
	}

	// Debug drawing og colliders.
	// Only when the user has enabled the option in 3D scene view (not Canvas mode)
	if (m_showColliders && !canvasPreview)
	{
		// Append colliders to the frame render data for visualization in the editor viewport.
		m_editorRenderAssets->AppendColliders(frame, *activeScene, sourceView);
	}

	return {};
}











void EditorApp::RenderImGui()
{
	RenderMenuBar();
	RenderMainDockSpace();

	RenderHierarchyPanel();
	RenderInspectorPanel();
	RenderSceneViewPanel();
	RenderToolbar();
	RenderScriptsPanel();
	RenderAssetBrowserPanel();
	RenderTagManagerPanel();
	RenderDocumentDecisionModal();
	RenderOperationDiagnosticModal();

	ImGui::Render();
}

void EditorApp::RenderMainDockSpace()
{
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	const ImGuiID dockSpaceId = ImHashStr("EditorDockSpace");

	// Build only for a new workspace or an explicit reset. Rebuilding every
	// frame would overwrite layout changes made by the user.
	if (m_shouldBuildDefaultDockLayout)
	{
		BuildDefaultDockLayout(dockSpaceId);
		m_shouldBuildDefaultDockLayout = false;
	}

	ImGui::DockSpaceOverViewport(dockSpaceId, viewport);
}

void EditorApp::BuildDefaultDockLayout(unsigned int dockSpaceId)
{
	const ImGuiViewport* viewport = ImGui::GetMainViewport();

	ImGui::DockBuilderRemoveNode(dockSpaceId);
	ImGui::DockBuilderAddNode(dockSpaceId, ImGuiDockNodeFlags_DockSpace);
	ImGui::DockBuilderSetNodeSize(dockSpaceId, viewport->WorkSize);

	ImGuiID centerNode = dockSpaceId;
	ImGuiID leftNode = 0;
	ImGuiID rightNode = 0;
	ImGuiID toolbarNode = 0;
	ImGuiID scriptsNode = 0;

	ImGui::DockBuilderSplitNode(
		centerNode,
		ImGuiDir_Left,
		0.20f,
		&leftNode,
		&centerNode);
	ImGui::DockBuilderSplitNode(
		centerNode,
		ImGuiDir_Right,
		0.30f,
		&rightNode,
		&centerNode);
	ImGui::DockBuilderSplitNode(
		centerNode,
		ImGuiDir_Up,
		0.08f,
		&toolbarNode,
		&centerNode);
	ImGui::DockBuilderSplitNode(
		centerNode,
		ImGuiDir_Down,
		0.25f,
		&scriptsNode,
		&centerNode);

	ImGui::DockBuilderDockWindow("Hierarchy", leftNode);
	ImGui::DockBuilderDockWindow("Inspector", rightNode);
	ImGui::DockBuilderDockWindow("Toolbar", toolbarNode);
	ImGui::DockBuilderDockWindow("Scripts", scriptsNode);
	ImGui::DockBuilderDockWindow("Assets", scriptsNode);
	ImGui::DockBuilderDockWindow("Scene", centerNode);
	ImGui::DockBuilderFinish(dockSpaceId);
}

void EditorApp::RenderHierarchyPanel()
{
	IEditorDocument* document = GetActiveEditDocument();
	SceneBase* editScene = document ? document->GetWorkingScene() : nullptr;
	EditorSelection* selection = document ? &document->GetSelection() : nullptr;
	EditorViewportContext* viewport = document ? &document->GetViewportContext() : nullptr;
	HierarchyPanel::Callbacks callbacks;
	callbacks.onSelectionChanging = [this]()
	{
		StopAllEditTransactions();
	};

	callbacks.onRenameActor = [this, document, editScene](
		const Guid& targetActorGuid,
		const std::string& newName) -> bool
	{
		if (!document || !editScene || m_editorMode != EditorMode::Edit)
		{
			return false;
		}

		Actor* actor = editScene->ResolveActor(targetActorGuid);

		if (!actor)
		{
			return false;
		}

		const std::string oldName = actor->GetName();
		const bool succeeded =
			document->ExecuteCommand(std::make_unique<RenameActorCommand>(editScene, targetActorGuid, newName));

		if (succeeded)
		{
			DBG(
				"EditorApp: Renamed Actor '%s' to '%s' through command history.",
				oldName.c_str(),
				newName.c_str());
		}
		else
		{
			DBG("EditorApp: Failed to rename Actor '%s' to '%s'.", oldName.c_str(), newName.c_str());
		}

		return succeeded;
	};

	callbacks.onCreateActor = [this, document, editScene](const std::string& name, const Guid& parentGuid) -> bool
	{
		if (!document || !editScene || m_editorMode != EditorMode::Edit)
		{
			return false;
		}

		Actor::InitDesc desc;
		desc.name = name;

		const bool succeeded = document->ExecuteCommand(
			std::make_unique<CreateActorCommand>(editScene, desc, parentGuid));

		if (succeeded)
		{
			DBG(
				"EditorApp: Created new actor '%s' through command history.",
				name.c_str());
		}
		else
		{
			DBG("EditorApp: Failed to create actor '%s'.", name.c_str());
		}

		if (succeeded)
		{
			m_hierarchyPanel.SetDiagnostic({});
		}

		return succeeded;
	};

	callbacks.onDeleteActor =
		[this, document, editScene](const Guid& actorGuid) -> bool
	{
		if (!document || !editScene || m_editorMode != EditorMode::Edit || !actorGuid.IsValid())
		{
			return false;
		}

		Actor* actor = editScene->ResolveActor(actorGuid);

		if (!actor || actor->IsDestroyed())
		{
			return false;
		}

		const std::string actorName = actor->GetName();

		const auto* member = editScene->GetImprintInstances().FindMember(actor->GetHandle());
		std::unique_ptr<IEditorCommand> command;

		if (member && m_pActorImprintSystem)
		{
			command = std::make_unique<DeleteActorImprintInstanceCommand>(
				*editScene,
				*m_pActorImprintSystem,
				actorGuid);
		}
		else
		{
			command = std::make_unique<DeleteActorCommand>(editScene, actorGuid);
		}

		const bool succeeded = document->ExecuteCommand(std::move(command));

		if (succeeded)
		{
			DBG("EditorApp: Deleted Actor '%s' through command history.", actorName.c_str());
		}
		else
		{
			DBG("EditorApp: Failed to delete Actor '%s'.", actorName.c_str());
		}

		if (succeeded)
		{
			m_hierarchyPanel.SetDiagnostic({});
		}

		return succeeded;
	};

	callbacks.onReparentActor =
		[this, document, editScene](const Guid& actorGuid, const Guid& newParentGuid) -> bool
	{
		if (!document || !editScene || m_editorMode != EditorMode::Edit || !actorGuid.IsValid())
		{
			return false;
		}

		Actor* actor = editScene->ResolveActor(actorGuid);

		if (!actor || actor->IsDestroyed())
		{
			return false;
		}

		Actor* newParent = newParentGuid.IsValid()
							   ? editScene->ResolveActor(newParentGuid)
							   : nullptr;

		if (newParentGuid.IsValid() &&
			(!newParent || newParent->IsDestroyed()))
		{
			return false;
		}

		// Get name for debug logging
		const std::string actorName = actor->GetName();
		const std::string parentName = newParent
										   ? newParent->GetName()
										   : "Scene Root";

		// Execute the reparenting command through the command history
		const bool succeeded =
			document->ExecuteCommand(
				std::make_unique<ReparentActorCommand>(
					editScene,
					actorGuid,
					newParentGuid));

		if (succeeded)
		{
			DBG(
				"EditorApp: Reparented Actor '%s' to '%s' through command history.",
				actorName.c_str(),
				parentName.c_str());
		}
		else
		{
			DBG("EditorApp: Failed to reparent Actor '%s' to '%s'.", actorName.c_str(), parentName.c_str());
		}

		if (succeeded)
		{
			m_hierarchyPanel.SetDiagnostic({});
		}

		return succeeded;
	};

	callbacks.onInstantiateActorImprint =
		[this, document, editScene, selection](const Guid& assetGuid, const Guid& parentGuid) -> bool
	{
		if (!document || document->GetType() != EditorDocumentType::Scene || !editScene ||
			!selection || !m_pActorImprintSystem || m_editorMode != EditorMode::Edit)
		{
			return false;
		}

		auto command =
			std::make_unique<InstantiateActorImprintCommand>(
				*editScene,
				*m_pActorImprintSystem,
				assetGuid,
				parentGuid);

		if (!command->Execute())
		{
			return false;
		}

		const Guid rootActorGuid = command->GetRootActorGuid();

		if (!document->RecordExecutedCommand(std::move(command)))
		{
			return false;
		}

		StopAllEditTransactions();
		selection->SelectActor(rootActorGuid);

		DBG("EditorApp: Instantiated ActorImprint %s through command history.",
			assetGuid.ToString().c_str());
		return true;
	};

	SceneBase* activeScene = GetActiveScene();

	callbacks.onOpenCanvas = [viewport, activeScene](const Guid& actorGuid)
	{
		if (!viewport || !activeScene || !actorGuid.IsValid())
		{
			return;
		}

		Actor* actor = activeScene->ResolveActor(actorGuid);

		if (!actor || actor->IsDestroyed() || !actor->GetComponentByClass<Canvas>())
		{
			return;
		}

		// Open the CanvasActor in the Canvas View by setting the Actor in the context
		if (viewport->GetCanvasEditContext().OpenFromActor(actor))
		{
			// Set the scene view panel to Canvas mode when a canvas is opened
			viewport->SetViewMode(EditorViewportMode::Canvas);
		}
	};

	callbacks.canEdit = m_editorMode == EditorMode::Edit && editScene != nullptr;

	if (selection)
	{
		m_hierarchyPanel.Render(activeScene, *selection, callbacks);
	}
}

void EditorApp::RenderInspectorPanel()
{
	IEditorDocument* document = GetActiveEditDocument();
	SceneBase* editScene = document ? document->GetWorkingScene() : nullptr;
	EditorSelection* selection = document ? &document->GetSelection() : nullptr;
	InspectorContext context;
	context.assetManager = m_pAssetManager.get();
	context.scene = GetActiveScene();

	InspectorState inspectorState = InspectorState::ReadOnly;

	if (editScene && m_editorMode == EditorMode::Edit)
	{
		inspectorState = InspectorState::Editable;
	}

	context.state = inspectorState;

	InspectorPanel::Callbacks callbacks;
	callbacks.onChangeActorTag =
		[this, document, editScene, inspectorState](const Guid& actorGuid, TagId newTag)
	{
		if (!document || !editScene || inspectorState != InspectorState::Editable)
		{
			return false;
		}

		const bool succeeded =
			document->ExecuteCommand(std::make_unique<ChangeActorTagCommand>(editScene, actorGuid, newTag));

		if (!succeeded)
		{
			m_operationDiagnostic = "The Actor tag edit could not be committed to the active Document.";
			m_openOperationDiagnosticPopup = true;
		}

		return succeeded;
	};

	// Callback for adding a component to an actor.
	callbacks.onAddComponent =
		[this, document, editScene, inspectorState](const Guid& actorGuid, const std::string& componentName)
	{
		if (!document || !editScene || inspectorState != InspectorState::Editable)
		{
			return false;
		}

		const bool succeeded =
			document->ExecuteCommand(std::make_unique<AddComponentCommand>(editScene, actorGuid, componentName));

		if (!succeeded)
		{
			DBG("The structural operation failed.");
		}

		return succeeded;
	};

	// Callback for removing a component from an actor.
	callbacks.onRemoveComponent =
		[this, document, editScene, inspectorState](
			const Guid& actorGuid,
			const std::string& componentName,
			std::size_t occurrenceIndex)
	{
		if (!document || !editScene || inspectorState != InspectorState::Editable)
		{
			return false;
		}

		m_inspectorPanel.CancelActiveEdit();

		const bool succeeded = document->ExecuteCommand(
			std::make_unique<RemoveComponentCommand>(
				editScene,
				actorGuid,
				componentName,
				occurrenceIndex));

		if (!succeeded)
		{
			DBG("The structural operation failed.");
		}

		return succeeded;
	};

	callbacks.onEditProperty =
		[this, document, editScene, inspectorState](
			const ComponentPropertyIdentity& identity,
			const PropertyValue& before,
			const PropertyValue& after)
	{
		if (!document || !editScene || inspectorState != InspectorState::Editable)
		{
			return false;
		}

		const bool succeeded = document->RecordExecutedCommand(
			std::make_unique<ComponentPropertyEditCommand>(
				editScene,
				identity,
				before,
				after));

		if (!succeeded)
		{
			m_operationDiagnostic = "The property edit could not be committed to the active Document.";
			m_openOperationDiagnosticPopup = true;
		}

		return succeeded;
	};

	SceneBase* activeScene = GetActiveScene();
	m_inspectorPanel.Render(
		selection ? selection->ResolveActor(activeScene) : nullptr,
		context,
		callbacks);
}

namespace
{
	Transform* ResolveSceneTransform(Actor* actor)
	{
		if (!actor || actor->IsDestroyed())
		{
			return nullptr;
		}

		return static_cast<Transform*>(actor->GetComponentByExactType(typeid(Transform), 0));
	}

	RectTransform* ResolveCanvasRect(Actor* actor)
	{
		if (!actor || actor->IsDestroyed())
		{
			return nullptr;
		}

		return static_cast<RectTransform*>(actor->GetComponentByExactType(typeid(RectTransform), 0));
	}

	const Vector3 canvasUnitCorners[4]{
		{ -0.5f,  0.5f, 0.0f }, { 0.5f,  0.5f, 0.0f },
		{  0.5f, -0.5f, 0.0f }, {-0.5f, -0.5f, 0.0f }
	};

	ViewportCanvasRect ProjectViewportRect(const Vector3(&corners)[4],
		const Matrix4x4& toClip, ViewportCanvasRole role)
	{
		ViewportCanvasRect rect;
		rect.role = role;

		for (size_t i = 0; i < 4; i++)
		{
			const Vector3 ndc = toClip.TransformPoint(corners[i]);
			rect.corners[i] = Vector2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
		}

		return rect;
	}

	// Solve the projected 2D basis, including its rotation and non-uniform scale.
	std::optional<Vector2> ResolveCanvasDelta(
		const Vector2& axisX, const Vector2& axisY, const Vector2& delta)
	{
		const double determinant = double(axisX.x) * axisY.y - double(axisX.y) * axisY.x;
		const double basisArea = std::hypot(double(axisX.x), double(axisX.y)) *
			std::hypot(double(axisY.x), double(axisY.y));

		if (!(std::fabs(determinant) > basisArea * 0.00001))
		{
			return std::nullopt;
		}

		const Vector2 result(
			static_cast<float>((double(delta.x) * axisY.y - double(delta.y) * axisY.x) / determinant),
			static_cast<float>((double(axisX.x) * delta.y - double(axisX.y) * delta.x) / determinant));
		if (!ValueValidation::Finite2(result))
		{
			return std::nullopt;
		}

		return result;
	}

	void SetCanvasPivot(RectTransformEditState& state, const Vector2& pivot)
	{
		const Vector2 clamped(std::clamp(pivot.x, 0.0f, 1.0f), std::clamp(pivot.y, 0.0f, 1.0f));
		const Vector2 delta = clamped - state.pivot;
		state.anchoredPosition += Vector2(delta.x * state.size.x, delta.y * state.size.y);
		state.pivot = clamped;
	}

	bool PrepareCanvasRectGizmo(Actor& actor, const RectTransform& rect,
		const Matrix4x4& worldToClip, CanvasRectGizmo& gizmo)
	{
		gizmo.outline = ProjectViewportRect(canvasUnitCorners, rect.GetWorldMatrix() * worldToClip,
			ViewportCanvasRole::Selected);
		for (const Vector2& corner : gizmo.outline.corners)
		{
			if (!ValueValidation::Finite2(corner))
			{
				return false;
			}
		}

		gizmo.pivot = rect.GetPivot();
		if (!ValueValidation::Finite2(gizmo.pivot) || !ValueValidation::Finite2(rect.GetAnchoredPosition()))
		{
			return false;
		}

		Actor* parent = actor.GetParent();
		const Transform* parentTransform = parent ? parent->GetComponentByClass<Transform>() : nullptr;
		const Matrix4x4 parentWorld = parentTransform
			? parentTransform->GetWorldTransform().GetMatrix() : Matrix4x4::Identity();
		const Matrix4x4 parentToClip = parentWorld * worldToClip;
		const Vector3 x = parentToClip.TransformDirection(Vector3::Right());
		const Vector3 y = parentToClip.TransformDirection(Vector3::Up());
		gizmo.parentX = Vector2(x.x * 0.5f, -x.y * 0.5f);
		gizmo.parentY = Vector2(y.x * 0.5f, -y.y * 0.5f);

		const auto& corners = gizmo.outline.corners;
		const Vector2 right = corners[1] - corners[0];
		const Vector2 down = corners[3] - corners[0];
		const Vector2 zero = Vector2::Zero();
		gizmo.canMove = ResolveCanvasDelta(gizmo.parentX, gizmo.parentY, zero).has_value();
		gizmo.canDragPivot = ResolveCanvasDelta(right, down, zero).has_value();
		const Vector2 size = rect.GetSize();
		const bool hasPositiveSize = size.x > 0.0f && size.y > 0.0f && ValueValidation::Finite2(size);
		gizmo.canResize = gizmo.canMove && gizmo.canDragPivot && hasPositiveSize;
		return true;
	}

	bool CanMoveSceneTransform(const Transform3D& parentWorld)
	{
		constexpr float minimumScale = 0.000001f;
		const Vector3& scale = parentWorld.scale;
		return ValueValidation::Finite3(scale) &&
			std::fabs(scale.x) > minimumScale &&
			std::fabs(scale.y) > minimumScale &&
			std::fabs(scale.z) > minimumScale;
	}

	bool TryApplySceneTransform(
		const SceneTransformGizmo& gizmo,
		const Transform3D& parentWorld,
		const Transform3D& before,
		Transform3D& after)
	{
		after = before;

		switch (gizmo.tool)
		{
		case SceneTransformTool::Move:
			if (!gizmo.canMove)
			{
				return false;
			}

			after.position = parentWorld.GetInverseMatrix().TransformPoint(gizmo.matrix.GetTranslation());
			return ValueValidation::Finite3(after.position);

		case SceneTransformTool::Rotate:
		{
			Vector3 position;
			Vector3 scale;
			Quaternion worldRotation;

			if (!gizmo.matrix.Decompose(position, worldRotation, scale))
			{
				return false;
			}

			after.rotation = parentWorld.rotation.Inverse() * worldRotation;
			
			if (!ValueValidation::NormalizeRotation(after.rotation))
			{
				return false;
			}

			// Match the starting quaternion's sign for Transform3D equality.
			if (after.rotation.Dot(before.rotation) < 0.0f)
			{
				after.rotation = Quaternion(-after.rotation.x, -after.rotation.y,
					-after.rotation.z, -after.rotation.w);
			}

			return true;
		}

		case SceneTransformTool::Scale:
		{
			const Vector3 factor = gizmo.matrix.GetScale();
			after.scale = Vector3(
				before.scale.x * factor.x,
				before.scale.y * factor.y,
				before.scale.z * factor.z);

			return ValueValidation::Finite3(after.scale);
		}

		case SceneTransformTool::View:
			return false;
		}

		return false;
	}
}

void EditorApp::RenderSceneViewPanel()
{
	EditorViewportContext* viewport = GetActiveViewportContext();
	EditorSelection* selection = GetActiveSelection();
	const std::vector<EditorDocumentInfo> documents = m_documentManager.GetDocuments();

	std::optional<EditorDocumentId> activateDocumentRequest;
	std::optional<EditorDocumentId> closeDocumentRequest;

	DocumentTabBar::Callbacks documentCallbacks;
	documentCallbacks.canInteract = m_editorMode == EditorMode::Edit && !m_documentWorkflow.IsExitPending();

	documentCallbacks.onActivate = [&activateDocumentRequest](EditorDocumentId id)
		{
			activateDocumentRequest = id;
		};

	documentCallbacks.onClose = [&closeDocumentRequest](EditorDocumentId id)
		{
			closeDocumentRequest = id;
		};

	const bool canEditScene =
		m_editorMode == EditorMode::Edit &&
		viewport &&
		!m_documentWorkflow.IsExitPending();
	const bool canUseGizmo = canEditScene && !m_inspectorPanel.HasActiveEdit();
	
	Actor* gizmoActor = canUseGizmo && selection ? selection->ResolveActor(GetEditScene()) : nullptr;
	Transform* gizmoTransform = ResolveSceneTransform(gizmoActor);
	CanvasRectGizmo canvasGizmo;
	ViewportOverlayData overlayData;

	if (m_editorMode == EditorMode::Edit)
	{
		overlayData = BuildViewportOverlayData(m_editorRenderAssets->Width(), m_editorRenderAssets->Height(),
			canUseGizmo ? &canvasGizmo : nullptr);
	}

	RectTransform* gizmoRect = canvasGizmo.actorGuid.IsValid() ? ResolveCanvasRect(gizmoActor) : nullptr;

	if (m_rectTransformEditTransaction)
	{
		const auto& edit = *m_rectTransformEditTransaction;
		const bool sameContext = edit.documentId == canvasGizmo.document && edit.canvasGuid == canvasGizmo.canvasGuid;
		const bool sameTarget = gizmoRect && edit.actorGuid == canvasGizmo.actorGuid &&
			edit.parent == gizmoActor->GetParentHandle();
		const bool cancelRequested = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::GetIO().AppFocusLost;

		if (!sameContext || !sameTarget || cancelRequested)
		{
			CancelRectTransformEdit();
			gizmoRect = nullptr; // The overlay was built from the pose before rollback.
		}
		else
		{
			canvasGizmo.activeHandle = edit.handle;
		}
	}

	if (m_transformEditTransaction)
	{
		const auto& edit = *m_transformEditTransaction;
		const bool sameDocument = edit.documentId == m_documentManager.GetActiveDocumentId();
		const bool sameTarget =
			gizmoTransform &&
			edit.actorGuid == gizmoActor->GetGuid() &&
			edit.parent == gizmoActor->GetParentHandle();

		if (!sameDocument || !sameTarget)
		{
			CancelTransformEdit();
		}
		else if (ImGui::GetIO().AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
		{
			CancelTransformEdit();
		}
	}

	SceneTransformGizmo transformGizmo;
	Transform3D parentWorld;

	if (gizmoTransform)
	{
		// EditorUpdate skips inactive roots. Refresh the world pose for a hierarchy selection.
		if (!IsActorHierarchyActive(gizmoActor))
		{
			Actor* root = gizmoActor;

			while (Actor* parent = root->GetParent())
			{
				root = parent;
			}

			root->FlushTransform();
		}

		Actor* parent = gizmoActor->GetParent();
		Transform* parentTransform = parent ? parent->GetComponentByClass<Transform>() : nullptr;

		if (parentTransform)
		{
			parentWorld = parentTransform->GetWorldTransform();
		}

		Transform3D handle = gizmoTransform->GetWorldTransform();
		handle.scale = Vector3::One();
		const bool hasValidPose =
			ValueValidation::Finite3(handle.position) &&
			ValueValidation::NormalizeRotation(handle.rotation);

		if (hasValidPose)
		{
			// A tab click can enter Scene during Render, so use its 3D camera directly.
			const CameraInfo& camera = viewport->GetSceneCamera().GetCamera().GetCameraInfo();
			transformGizmo.view = camera.viewMatrix;
			transformGizmo.projection = camera.projMatrix;
			transformGizmo.matrix = handle.GetMatrix();
			transformGizmo.canMove = CanMoveSceneTransform(parentWorld);
			transformGizmo.isDragging = m_transformEditTransaction.has_value();
		}
		else
		{
			gizmoTransform = nullptr;
		}
	}

	// Render the scene view panel with the scene color render target
	m_sceneViewPanel.Render(
		m_sceneImage,
		m_editorRenderAssets->Width(),
		m_editorRenderAssets->Height(),
		viewport,
		overlayData,
		canEditScene,
		gizmoTransform ? &transformGizmo : nullptr,
		gizmoRect ? &canvasGizmo : nullptr,
		documents,
		documentCallbacks
	);

	// Document changes are committed only after SceneViewPanel is finished with
	// pointers from the previously active Document. A tab interaction also ends
	// viewport input handling for this frame.
	if (closeDocumentRequest)
	{
		StopAllEditTransactions();
		const EditorDocumentWorkflowResult result = m_documentWorkflow.RequestClose(*closeDocumentRequest);

		if (result == EditorDocumentWorkflowResult::ConfirmationRequired)
		{
			m_documentDecisionDiagnostic.clear();
			m_openDocumentDecisionPopup = true;
		}
		else if (result == EditorDocumentWorkflowResult::Closed)
		{
		}

		return;
	}

	if (activateDocumentRequest)
	{
		StopAllEditTransactions();

		if (m_documentWorkflow.Activate(*activateDocumentRequest))
		{
		}

		return;
	}

	if (transformGizmo.wasDrawn && gizmoTransform)
	{
		ApplySceneTransformGizmo(*gizmoActor, *gizmoTransform, parentWorld, transformGizmo);
	}
	else if (m_transformEditTransaction)
	{
		CancelTransformEdit();
	}

	if (canvasGizmo.wasDrawn && gizmoRect)
	{
		ApplyCanvasRectGizmo(*gizmoActor, *gizmoRect, canvasGizmo);
	}
	else if (m_rectTransformEditTransaction)
	{
		CancelRectTransformEdit();
	}

	if (m_editorMode == EditorMode::Edit && viewport)
	{
		SceneBase* activeScene = GetActiveScene();

		SceneNavigationInput sceneNavigationInput;

		if (m_sceneViewPanel.ConsumeSceneNavigationInput(sceneNavigationInput))
		{
			ApplySceneNavigationInput(
				sceneNavigationInput,
				m_timeManager.GetDeltaTime());
		}

		// Handle the user manipulation in the Canvas View
		CanvasNavigationInput navigationInput;

		if (m_sceneViewPanel.ConsumeCanvasNavigationInput(navigationInput))
		{
			ApplyCanvasNavigationInput(
				navigationInput,
				m_editorRenderAssets->Width(),
				m_editorRenderAssets->Height()
			);
		}

		// Handle the opening Canvas in the Canvas View mode if the user clicks a Canvas in the breadcrumb list
		Guid canvasActorGuid;

		if (m_sceneViewPanel.ConsumeCanvasOpenRequest(canvasActorGuid))
		{
			Actor* canvasActor = activeScene
				? activeScene->ResolveActor(canvasActorGuid) : nullptr;

			if (canvasActor && !canvasActor->IsDestroyed() && canvasActor->GetComponentByClass<Canvas>())
			{
				CancelRectTransformEdit();
				viewport->GetCanvasEditContext().OpenFromActor(canvasActor);
			}
		}

		const auto pick = m_sceneViewPanel.ConsumePickRequest();
		if (!pick)
		{
			return;
		}

		if (pick->actorGuid.IsValid())
		{
			const Actor* actor = activeScene ? activeScene->ResolveActor(pick->actorGuid) : nullptr;
			if (selection && IsActorHierarchyActive(actor) && actor->GetComponentByClass<SpotLightComponent>())
			{
				CancelViewportPick();
				StopAllEditTransactions();
				selection->SelectActor(pick->actorGuid);
			}
			return;
		}

		RequestViewportPick(pick->viewportUV);
	}
}

void EditorApp::RenderMenuBar()
{
	IEditorDocument* document = GetActiveEditDocument();
	SceneBase* editScene = document ? document->GetWorkingScene() : nullptr;
	MenuBar::Callbacks callbacks;

	callbacks.onSaveDocument = [this]()
	{
		if (m_editorMode != EditorMode::Edit)
		{
			return;
		}

		IEditorDocument* activeDocument = GetActiveEditDocument();

		if (activeDocument && !SaveEditorDocument(m_documentManager.GetActiveDocumentId()))
		{
			DBG("EditorApp: Save failed.");
		}
	};

	callbacks.onUndo = [this]()
	{
		if (m_editorMode != EditorMode::Edit)
		{
			return;
		}

		// Cancel the current editing transaction
		CancelTransformEdit();
		CancelRectTransformEdit();

		IEditorDocument* activeDocument = GetActiveEditDocument();

		if (activeDocument && activeDocument->Undo())
		{
			DBG("EditorApp: Undo succeeded.");
		}
		else
		{
			DBG("EditorApp: Undo failed.");
		}
	};

	callbacks.onRedo = [this]()
	{
		if (m_editorMode != EditorMode::Edit)
		{
			return;
		}

		// Cancel the current editing transaction
		CancelTransformEdit();
		CancelRectTransformEdit();

		IEditorDocument* activeDocument = GetActiveEditDocument();

		if (activeDocument && activeDocument->Redo())
		{
			DBG("EditorApp: Redo succeeded.");
		}
		else
		{
			DBG("EditorApp: Redo failed.");
		}
	};

	callbacks.onResetLayout = [this]()
		{
			m_shouldBuildDefaultDockLayout = true;
		};

	callbacks.onBuildGame = [this]()
	{
		if (m_editorMode != EditorMode::Edit)
		{
			return;
		}

		ProjectBuilder::ReconfigureAndBuild("101Game", "Debug");
	};

	callbacks.onReloadGameCode = [this](bool reconfigure)
	{
		if (m_editorMode != EditorMode::Edit)
		{
			return;
		}

		ReloadGameCode(reconfigure);
	};

	callbacks.onCreateScript = [this](const std::string& name, bool isBehavior)
	{
		if (m_editorMode != EditorMode::Edit)
		{
			return;
		}

		bool generated;

		if (isBehavior)
		{
			generated = BehaviorTemplateGenerator::Generate(name);
		}
		else
		{
			generated = ClassTemplateGenerator::Generate(name);
		}

		if (generated)
		{
			DBG(
				"EditorApp: Generated %s template '%s'",
				isBehavior ? "Behavior" : "class",
				name.c_str());

			ReloadGameCode(true);
		}
	};

	callbacks.canUndo = m_editorMode == EditorMode::Edit && document &&
		document->GetCommandHistory().CanUndo();
	callbacks.canRedo = m_editorMode == EditorMode::Edit && document &&
		document->GetCommandHistory().CanRedo();
	callbacks.canSave = m_editorMode == EditorMode::Edit && document != nullptr;
	callbacks.canModifyScripts = m_editorMode == EditorMode::Edit && editScene != nullptr;
	callbacks.canModifyActorImprints = false; // TODO: Implement this when ActorImprint editing is supported in the editor.
	callbacks.canBuild = m_editorMode == EditorMode::Edit && editScene != nullptr;

	m_menuBar.Render(callbacks);
}

void EditorApp::RenderToolbar()
{
	IEditorDocument* document = GetActiveEditDocument();
	Toolbar::Callbacks callbacks;

	callbacks.onPlay = [this]()
		{
			m_pendingModeTransition = EditorModeTransition::EnterPlay;
		};

	callbacks.onStop = [this]()
		{
			m_pendingModeTransition = EditorModeTransition::ExitPlay;
		};
	callbacks.onShowCollidersChanged = [this](bool visible)
	{
		m_showColliders = visible;

		if (!visible)
		{
		}
	};

	callbacks.canPlay = m_editorMode == EditorMode::Edit && document &&
		document->CanEnterPlay();
	callbacks.canStop = m_editorMode == EditorMode::Play && m_pPlayScene != nullptr;
	callbacks.showColliders = m_showColliders;

	m_toolbar.Render(callbacks);
}

void EditorApp::RenderScriptsPanel()
{
	SceneBase* editScene = GetEditScene();
	ScriptsPanel::Callbacks callbacks;

	callbacks.onDelete = [this](const std::string& name)
	{
		if (m_editorMode != EditorMode::Edit)
		{
			return;
		}

		DeleteScript(name);
	};

	callbacks.onOpen = [](const std::string& name)
		{
			namespace fs = std::filesystem;

			const std::string basePath = PathManager::Resolve("Game/GameCode/" + name);

			const std::string headerPath = basePath + ".h";
			const std::string sourcePath = basePath + ".cpp";

			const auto openFile = [&name](const std::string& path)
				{
					if (!fs::exists(path))
					{
						DBG("EditorApp: File '%s' does not exist.", path.c_str());
						return;
					}

					ShellExecuteA(
						nullptr,
						"open",
						path.c_str(),
						nullptr,
						nullptr,
						SW_SHOWNORMAL
					);

					if (GetLastError() != ERROR_SUCCESS)
					{
						DBG("EditorApp: Failed to open file '%s' in default editor.", path.c_str());
					}
				};

			openFile(headerPath);
			openFile(sourcePath);

			DBG("EditorApp: Opening %s in default editor", name.c_str());
		};

	callbacks.canDelete = m_editorMode == EditorMode::Edit && editScene != nullptr;

	m_scriptsPanel.Render(callbacks, editScene);
}

void EditorApp::RenderTagManagerPanel()
{
	TagManagerPanel::Callbacks callbacks;
	auto report = [this](const TagManagementResult& result)
	{
		if (result)
		{
			m_operationDiagnostic = "Project Tags updated.";
		}
		else
		{
			m_operationDiagnostic = result.error;

			for (const TagUsage& usage : result.usages)
			{
				m_operationDiagnostic += "\n- " + usage.location;
			}
		}

		m_openOperationDiagnosticPopup = true;
		return static_cast<bool>(result);
	};

	const std::string settingsPath = PathManager::Resolve("project.101");

	callbacks.onCreate = [this, settingsPath, report](const std::string& name)
	{
		return report(TagManagementWorkflow::Create(name, m_projectSettings, settingsPath));
	};

	callbacks.onRename = [this, settingsPath, report](const std::string& oldName, const std::string& newName)
	{
		return report(TagManagementWorkflow::Rename(
			oldName,
			newName,
			m_projectSettings,
			settingsPath,
			*m_pAssetManager,
			m_documentManager));
	};

	callbacks.onDelete = [this, settingsPath, report](const std::string& name)
	{
		return report(TagManagementWorkflow::Delete(
			name,
			m_projectSettings,
			settingsPath,
			*m_pAssetManager,
			m_documentManager));
	};

	m_tagManagerPanel.Render(m_projectSettings.GetUserTags(), callbacks);
}

void EditorApp::RenderDocumentDecisionModal()
{
	if (m_openDocumentDecisionPopup)
	{
		ImGui::OpenPopup("Unsaved Document");
		m_openDocumentDecisionPopup = false;
	}

	if (!ImGui::BeginPopupModal(
		"Unsaved Document",
		nullptr,
		ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}

	if (m_pendingSceneAction != PendingSceneAction::None)
	{
		IEditorDocument* sceneDocument = m_documentManager.FindFirst(EditorDocumentType::Scene);
		const std::string sceneDisplayName = sceneDocument
			? std::string(sceneDocument->GetDisplayName())
			: "Scene";
		ImGui::Text("Save changes to '%s'?", sceneDisplayName.c_str());
		ImGui::TextUnformatted("The requested Scene operation will replace the current Scene.");

		if (!m_documentDecisionDiagnostic.empty())
		{
			ImGui::TextWrapped("%s", m_documentDecisionDiagnostic.c_str());
		}

		auto clearPending = [this]()
		{
			m_pendingSceneAction = PendingSceneAction::None;
			m_pendingSceneName.clear();
			m_pendingSceneDirectory.clear();
			m_pendingSceneGuid = {};
		};

		if (ImGui::Button("Save", ImVec2(120, 0)))
		{
			EditorDocumentId id;

			for (const auto& info : m_documentManager.GetDocuments())
			{
				if (m_documentManager.FindDocument(info.id) == sceneDocument)
				{
					id = info.id;
					break;
				}
			}

			if (!id.IsValid() || !SaveEditorDocument(id))
			{
				m_documentDecisionDiagnostic = "Save failed. The current Scene was preserved.";
			}
			else
			{
				m_documentDecisionDiagnostic.clear();
				ExecutePendingSceneAction();
				ImGui::CloseCurrentPopup();
			}
		}

		ImGui::SameLine();

		if (ImGui::Button("Discard", ImVec2(120, 0)))
		{
			m_documentDecisionDiagnostic.clear();
			ExecutePendingSceneAction();
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Cancel", ImVec2(120, 0)))
		{
			clearPending();
			m_documentDecisionDiagnostic.clear();
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
		return;
	}

	IEditorDocument* document = m_documentManager.FindDocument(m_documentWorkflow.GetPendingDocumentId());

	if (!document)
	{
		m_documentWorkflow.CancelPending();
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}

	ImGui::Text("Save changes to '%s'?",
		std::string(document->GetDisplayName()).c_str());
	const char* closeExplanation = m_documentWorkflow.IsExitPending()
		? "The Editor will exit after every modified document is resolved."
		: "Closing this document will discard unsaved changes.";
	ImGui::TextUnformatted(closeExplanation);

	if (!m_documentDecisionDiagnostic.empty())
	{
		ImGui::TextWrapped("%s", m_documentDecisionDiagnostic.c_str());
	}

	const auto resolve = [this](EditorDocumentCloseDecision decision)
	{
		EditorDocumentWorkflowResult result = m_documentWorkflow.ResolvePending(decision);

		if (result == EditorDocumentWorkflowResult::SaveFailed)
		{
			m_documentDecisionDiagnostic = "Save failed. The document remains open.";
			return;
		}

		m_documentDecisionDiagnostic.clear();

		if (result == EditorDocumentWorkflowResult::ConfirmationRequired)
		{
			return;
		}

		if (result == EditorDocumentWorkflowResult::ExitReady)
		{
			ImGui::CloseCurrentPopup();
			CompleteExitRequest();
			return;
		}

		if (result == EditorDocumentWorkflowResult::Closed)
		{
		}

		ImGui::CloseCurrentPopup();
	};

	if (ImGui::Button("Save", ImVec2(120, 0)))
	{
		resolve(EditorDocumentCloseDecision::Save);
	}

	ImGui::SameLine();

	if (ImGui::Button("Discard", ImVec2(120, 0)))
	{
		resolve(EditorDocumentCloseDecision::Discard);
	}

	ImGui::SameLine();

	if (ImGui::Button("Cancel", ImVec2(120, 0)))
	{
		resolve(EditorDocumentCloseDecision::Cancel);
	}

	ImGui::EndPopup();
}

void EditorApp::RenderOperationDiagnosticModal()
{
	if (m_openOperationDiagnosticPopup)
	{
		ImGui::OpenPopup("Editor Operation Failed");
		m_openOperationDiagnosticPopup = false;
	}

	if (!ImGui::BeginPopupModal(
		"Editor Operation Failed",
		nullptr,
		ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}

	ImGui::TextWrapped("%s", m_operationDiagnostic.c_str());

	if (ImGui::Button("OK", ImVec2(120, 0)))
	{
		m_operationDiagnostic.clear();
		ImGui::CloseCurrentPopup();
	}

	ImGui::EndPopup();
}

void EditorApp::RenderAssetBrowserPanel()
{
	AssetBrowserPanel::Callbacks callbacks;

	callbacks.canRefresh = m_editorMode == EditorMode::Edit && m_pAssetManager != nullptr;

	callbacks.canCreate =
		callbacks.canRefresh &&
		!HasActiveEditTransaction() &&
		m_pendingSceneAction == PendingSceneAction::None;

	callbacks.onRefresh = [this]()
		{
			m_assetRefreshRequested = true;
		};

	callbacks.onCreateScene = [this](
		const std::filesystem::path & relativeDirectory,
		std::string_view name)
		{
			const bool accepted = RequestCreateScene(relativeDirectory, name);
		
			if (!accepted)
			{
				m_assetBrowserPanel.SetDiagnostic(m_operationDiagnostic);
			}

			return accepted;
		};

	if (m_pActorImprintSystem)
	{
		callbacks.onCreateActorImprint = [this](
			const std::filesystem::path & relativeDirectory,
			std::string_view name)
			{
				if (m_editorMode != EditorMode::Edit || !m_pAssetManager)
				{
					m_assetBrowserPanel.SetDiagnostic("ActorImprint creation is unavailable.");
					return false;
				}
			
				Guid createdGuid;
				std::string error;
			
				if (!ActorImprintAssetWorkflow::Create(
					relativeDirectory,
					name,
					*m_pAssetManager,
					m_engineContext,
					createdGuid,
					&error))
				{
					m_assetBrowserPanel.SetDiagnostic(error);
					return false;
				}
			
				RebuildAssetBrowserView();
				m_assetBrowserPanel.SelectAsset(createdGuid);
				return true;
			};
	}

	callbacks.queryActions = [this](const Guid& guid)
		{
			return QueryAssetActions(guid);
		};

	// Perform common action dor assets.
	callbacks.onAction = [this](
		AssetBrowserPanel::AssetAction action,
		const Guid& guid,
		std::string_view name
		)
		{
			return PerformAssetAction(action, guid, name);
		};

	// Move an asset file and its meta file to diffrent directly.
	callbacks.onMoveAsset = [this](const Guid& guid, const std::filesystem::path& directory)
	{
		PerformAssetMove(guid, directory);
	};

	// Import new asset files and reflesh asset catalog to be displayed on asset browser.
	callbacks.onImportFiles = [this](
		const std::filesystem::path& directory,
		 std::span<const std::filesystem::path> sources)
	{
		std::string diagnostic;
		if (AssetFileWorkflow::Import(*m_pAssetManager, directory, sources, diagnostic))
		{
			RebuildAssetBrowserView();
		}

		if (!diagnostic.empty())
		{
			m_operationDiagnostic = std::move(diagnostic);
			m_openOperationDiagnosticPopup = true;
		}
	};

	const auto drops = std::exchange(m_pendingExplorerDrops, {});

	// Load model clips fpr displaying modal dialog of animation clips
	if (m_pAssetManager)
	{
		callbacks.onLoadModelClips = [this](
			const Guid& guid,
			AssetBrowserPanel::ModelClips& outClips,
			std::string& diagnostic)
			{
				const AssetEntry* entry = m_pAssetManager->GetAssetEntry(guid);

				if (!entry || entry->type != AssetType::Mesh)
				{
					diagnostic = "The model asset is unavailable.";
					return false;
				}

				const std::string path = m_pAssetManager->GetAssetPath(guid);

				if (path.empty())
				{
					diagnostic = "The model has no source file.";
					return false;
				}

				rendering::assets::ModelData model;
				const auto loaded = rendering::assets::LoadModel(
					std::filesystem::path(m_pAssetManager->GetAssetRoot()),
					std::filesystem::path(path),
					model);

				if (!loaded.IsSuccess())
				{
					diagnostic = loaded.message;
					return false;
				}

				outClips.modelGuid = guid;
				outClips.modelName = StringEncoding::WideToUtf8(std::filesystem::path(path).filename().native());
				outClips.nodes = std::move(model.nodes);
				outClips.clips = std::move(model.animationClips);
				return true;
			};

		callbacks.onBrowseClipDirectory = [this](
			std::filesystem::path& directory,
			std::string& diagnostic)
			{
				return BrowseAnimationClipDirectory(
					m_window.GetHandle(), *m_pAssetManager, directory, diagnostic);
			};

		callbacks.onCreateAnimationClip = [this](
			const AssetBrowserPanel::ModelClips& model,
			std::size_t index,
			const std::filesystem::path& directory,
			std::string_view name,
			std::string& diagnostic)
			{
				Guid createdGuid;

				if (!AnimationClipAssetWorkflow::Create(
					*m_pAssetManager, directory, name, model.modelGuid,
					model.nodes, model.clips[index], createdGuid, diagnostic))
				{
					return false;
				}

				RebuildAssetBrowserView();
				m_assetBrowserPanel.SelectAsset(createdGuid);
				return true;
			};
	}

	m_assetBrowserPanel.Render(callbacks, drops);
}

AssetBrowserPanel::AssetActions EditorApp::QueryAssetActions(const Guid& guid) const
{
	AssetBrowserPanel::AssetActions result;

	if (!m_pAssetManager)
	{
		return result;
	}

	const AssetEntry* entry = m_pAssetManager->GetAssetEntry(guid);

	if (!entry)
	{
		result.renameReason = result.deleteReason = "The asset is missing.";
		return result;
	}

	const bool busy = m_editorMode != EditorMode::Edit ||
					  HasActiveEditTransaction() ||
					  m_pendingSceneAction != PendingSceneAction::None;

	if (busy)
	{
		result.renameReason = result.deleteReason = "The Editor is busy or in Play mode.";
		return result;
	}

	if (FindBuiltinMeshAsset(guid))
	{
		result.renameReason = result.deleteReason = "BuiltIn assets are read-only.";
		return result;
	}

	const bool scene = entry->type == AssetType::Scene;
	const bool imprint = entry->type == AssetType::ActorImprint;
	const bool open = m_documentManager.HasOpenSourceAsset(guid);

	result.canOpen = scene || (imprint && m_pActorImprintSystem != nullptr);
	result.canSetStartup = scene;
	result.editorStartup = scene && m_projectSettings.GetEditorStartupSceneGuid() == guid;
	result.gameStartup = scene && m_projectSettings.GetGameStartupSceneGuid() == guid;
	result.canRename = entry->type != AssetType::Texture;
	result.canDelete = !open && !result.editorStartup && !result.gameStartup;
	
	 if (!result.canRename)
	{
		result.renameReason = "Texture rename is disabled because model files may reference its path.";
	}

	if (imprint && open)
	{
		result.canRename = false;
		result.renameReason = "Close the ActorImprint Document before renaming.";
	}

	if (open)
	{
		result.deleteReason = "Close the asset Document before deleting.";
	}
	else if (result.editorStartup || result.gameStartup)
	{
		result.deleteReason = "Change the Startup Scene setting before deleting.";
	}

	if (imprint)
	{
		if (!m_pActorImprintSystem)
		{
			result.canRename = result.canDelete = false;
			result.renameReason = result.deleteReason = "ActorImprint system is unavailable.";
		}
		else if (m_pActorImprintSystem->GetLiveInstanceCount(guid) != 0)
		{
			result.canDelete = false;
			result.deleteReason = "Remove all loaded Scene Instances before deleting.";
		}
	}

	result.canMove = result.canRename && AssetFileWorkflow::SupportsMove(entry->type);
	return result;
}

void EditorApp::PerformAssetMove(const Guid& guid, const std::filesystem::path& directory)
{
	std::string error;
	try
	{
		const auto policy = QueryAssetActions(guid);
		if (!policy.canMove)
		{
			error = "This asset cannot be moved now.";
		}
		else
		{
			std::string path;
			if (AssetFileWorkflow::Move(*m_pAssetManager, guid, directory, path, error))
			{
				CompleteAssetPathChange(guid, path);
				return;
			}
		}
	}
	catch (const std::exception& exception)
	{
		error = exception.what();
	}

	m_operationDiagnostic = std::move(error);
	m_openOperationDiagnosticPopup = true;
}

void EditorApp::CompleteAssetPathChange(const Guid& guid, const std::string& path)
{
	for (const auto& document : m_documentManager.GetDocuments())
	{
		if (document.type == EditorDocumentType::Scene && document.sourceAssetGuid == guid)
		{
			auto* sceneDocument = static_cast<SceneEditorDocument*>(m_documentManager.FindDocument(document.id));
			if (sceneDocument)
			{
				sceneDocument->UpdateAssetPath(guid, path);
			}
		}
	}

	RebuildAssetBrowserView();
	m_assetBrowserPanel.SelectAsset(guid);
}

bool EditorApp::PerformAssetAction(
	AssetBrowserPanel::AssetAction action,
	const Guid& guid,
	std::string_view name)
{
	using Action = AssetBrowserPanel::AssetAction;
	
	auto fail = [this](const std::string& message)
	{
		m_assetBrowserPanel.SetDiagnostic(message);
		return false;
	};

	try
	{
		const auto policy = QueryAssetActions(guid);

		if (!m_pAssetManager)
		{
			return fail("AssetManager is unavailable.");
		}

		const AssetEntry* found = m_pAssetManager->GetAssetEntry(guid);

		if (!found)
		{
			return fail("The asset no longer exists.");
		}

		const AssetEntry entry = *found;

		switch (action)
		{
		case Action::Open:
			if (!policy.canOpen)
			{
				return fail("This asset cannot be opened now.");
			}

			if (entry.type == AssetType::Scene)
			{
				if (!RequestOpenScene(guid))
				{
					return fail("The Scene could not be opened.");
				}
				return true;
			}

			{
				StopAllEditTransactions();
 
				EditorDocumentId document;

				const bool opened =
					ActorImprintAssetWorkflow::OpenDocument(
						guid,
						*m_pAssetManager,
						*m_pActorImprintSystem,
						m_engineContext,
						m_documentManager,
						m_window.GetWidth(),
						m_window.GetHeight(),
						document);
				
				if (!opened)
				{
					return fail("The ActorImprint could not be opened.");
				}
				
				return true;
			}

		case Action::SetEditorStartup:
		case Action::SetGameStartup:
			if (!policy.canSetStartup)
			{
				return fail("Startup settings require an available Scene asset.");
			}

			{
				ProjectSettings candidate = m_projectSettings;
				
				if (action == Action::SetEditorStartup)
				{
					candidate.SetEditorStartupSceneGuid(guid);
				}
				else
				{
					candidate.SetGameStartupSceneGuid(guid);
				}
				
				std::string error;
				
				if (!candidate.Save(PathManager::Resolve("project.101"), &error))
				{
					return fail(error);
				}
				
				m_projectSettings = candidate;
				return true;
            }

        case Action::Rename:
			if (!policy.canRename)
			{
				return fail(policy.renameReason);
			}
			
			{
				std::string path;
				std::string error;
				
				if (entry.type == AssetType::Scene)
				{
					SceneAssetWorkflowError sceneError;
					
					if (!SceneAssetWorkflow::Rename(guid, name, *m_pAssetManager, path, &sceneError))
					{
						return fail(sceneError.message);
					}
				}
				else if (!AssetFileWorkflow::Rename(*m_pAssetManager, guid, name, path, error))
				{
					return fail(error);
				}
				
				CompleteAssetPathChange(guid, path);
				return true;
			}

		case Action::Delete:
			if (!policy.canDelete)
			{
				return fail(policy.deleteReason);
			}

			{
				std::string error;
				if (entry.type == AssetType::ActorImprint)
				{
					if (!ActorImprintAssetWorkflow::Delete(guid, *m_pAssetManager, *m_pActorImprintSystem, m_documentManager))
					{
						return fail("ActorImprint deletion failed. Check references and metadata.");
					}
				}
				else if (!AssetFileWorkflow::Delete(*m_pAssetManager, guid, error))
				{
					return fail(error);
				}

				RebuildAssetBrowserView();
				
				if (!error.empty())
				{
					m_assetBrowserPanel.SetDiagnostic(error);
				}

				return true;
			}

		default:
			return fail("Unsupported asset action.");
		}
	}
	catch (const std::exception& error)
	{
		return fail(error.what());
	}
}

void EditorApp::RebuildAssetBrowserView()
{
	if (!m_pAssetManager)
	{
		return;
	}

	if (!m_assetBrowserPanel.RebuildView(*m_pAssetManager))
	{
		DBG(
			"EditorApp: Asset Browser rebuild failed: %s",
			m_assetBrowserPanel.GetDiagnostic().c_str());
	}
}

bool EditorApp::HandleWindowCloseRequest()
{
	if (m_allowWindowClose)
	{
		return false;
	}

	StopAllEditTransactions();
	const EditorDocumentWorkflowResult result = m_documentWorkflow.RequestExit();

	if (result == EditorDocumentWorkflowResult::ExitReady)
	{
		m_allowWindowClose = true;
		return false;
	}

	if (result == EditorDocumentWorkflowResult::ConfirmationRequired)
	{
		m_documentDecisionDiagnostic.clear();
		m_openDocumentDecisionPopup = true;
	}

	return true;
}

void EditorApp::CompleteExitRequest()
{
	m_allowWindowClose = true;
	PostMessageW(
		m_window.GetHandle(),
		WM_CLOSE,
		0,
		0);
}

void EditorApp::ShutdownImGui()
{
	if (!ImGui::GetCurrentContext())
	{
		return;
	}

	if (m_imguiAdapter)
	{
		const auto result = m_imguiAdapter->Shutdown();
		(void)result;
		m_imguiAdapter.reset();
	}

	ImGui::GetIO().BackendFlags &= ~ImGuiBackendFlags_RendererHasTextures;
	ImGui::GetIO().BackendFlags &= ~ImGuiBackendFlags_RendererHasVtxOffset;
	ImGui::GetIO().BackendRendererName = nullptr;
	ImGui_ImplWin32_Shutdown();
	ImGui::DestroyContext();
}

SceneBase* EditorApp::GetActiveScene() const
{
	if (m_editorMode == EditorMode::Edit)
	{
		return GetEditScene();
	}

	if (m_editorMode == EditorMode::Play && m_pPlayScene)
	{
		return m_pPlayScene;
	}

	return nullptr;
}

IEditorDocument* EditorApp::GetActiveEditDocument()
{
	return m_documentManager.GetActiveDocument();
}

const IEditorDocument* EditorApp::GetActiveEditDocument() const
{
	return m_documentManager.GetActiveDocument();
}

SceneBase* EditorApp::GetEditScene() const
{
	const IEditorDocument* document = GetActiveEditDocument();
	return document ? const_cast<SceneBase*>(document->GetWorkingScene()) : nullptr;
}

EditorSelection* EditorApp::GetActiveSelection()
{
	IEditorDocument* document = GetActiveEditDocument();
	return document ? &document->GetSelection() : nullptr;
}

EditorViewportContext* EditorApp::GetActiveViewportContext()
{
	IEditorDocument* document = GetActiveEditDocument();
	return document ? &document->GetViewportContext() : nullptr;
}

const EditorViewportContext* EditorApp::GetActiveViewportContext() const
{
	const IEditorDocument* document = GetActiveEditDocument();
	return document ? &document->GetViewportContext() : nullptr;
}

void EditorApp::ApplySceneViewResizeRequest()
{
	EditorViewportContext* viewport = GetActiveViewportContext();
	SceneBase* editScene = GetEditScene();

	if (!viewport)
	{
		return;
	}

	UINT width = 0, height = 0;

	// Check if the scene view panel has requested a resize of the render target
	if (!m_sceneViewPanel.ConsumeResizeRequest(width, height))
	{
		return;
	}

	// Fix the reslolution in the Play Mode to the current scene render target size (no resizing allowed)
	if (m_editorMode == EditorMode::Play)
	{
		return;
	}

	// Resize the scene render targets (color and depth) to the new width and height
	if (!CheckRenderingResult(m_editorRenderAssets->Resize(width, height)))
	{
		return;
	}

	// Update the editor camera's lens parameters
	Camera& editorCamera = viewport->GetSceneCamera().GetCamera();
	CameraLens lens = editorCamera.GetCameraLens();
	lens.width = static_cast<float>(width);
	lens.height = static_cast<float>(height);

	editorCamera.SetCameraLens(lens);

	// Apply the viewport size to the scene and invalidate
	// all layout elements affected by the size change
	if (editScene)
	{
		editScene->SetViewportSize(width, height);
	}
}

void EditorApp::ApplySceneRenderTargetSizeToScene(SceneBase& scene)
{
	if (m_editorRenderAssets)
	{
		scene.SetViewportSize(m_editorRenderAssets->Width(), m_editorRenderAssets->Height());
	}
}

void EditorApp::ApplySceneTransformGizmo(
	Actor& actor,
	Transform& transform,
	const Transform3D& parentWorld,
	const SceneTransformGizmo& gizmo)
{
	if (gizmo.isUsing && !m_transformEditTransaction)
	{
		CancelViewportPick();
		BeginTransformEdit(actor, transform.GetLocalTransform());
	}

	if (!m_transformEditTransaction)
	{
		return;
	}

	if (gizmo.changed)
	{
		Transform3D after;
		const Transform3D& before = m_transformEditTransaction->before;

		if (TryApplySceneTransform(gizmo, parentWorld, before, after) &&
			!(after == transform.GetLocalTransform()))
		{
			ApplyTransformPreview(actor, transform, after);
		}
	}

	// A release over another window may not reach ImGuizmo's current handle.
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
	{
		EndTransformEdit(actor.GetGuid(), transform.GetLocalTransform());
	}
}

void EditorApp::ApplyTransformPreview(Actor& actor, Transform& transform, const Transform3D& state)
{
	transform.SetLocalTransform(state);
	actor.FlushTransform();

	if (m_showColliders)
	{
		actor.FlushColliderTransforms();
	}
}

void EditorApp::BeginTransformEdit(const Actor& actor, const Transform3D& before)
{
	CancelRectTransformEdit();

	TransformEditTransaction edit;
	edit.documentId = m_documentManager.GetActiveDocumentId();
	edit.actorGuid = actor.GetGuid();
	edit.parent = actor.GetParentHandle();
	edit.before = before;
	m_transformEditTransaction = edit;
}

void EditorApp::EndTransformEdit(const Guid& actorGuid, const Transform3D& after)
{
	if (!m_transformEditTransaction)
	{
		return;
	}

	const auto& edit = *m_transformEditTransaction;
	
	if (edit.actorGuid != actorGuid || edit.before == after)
	{
		CancelTransformEdit();
		return;
	}

	IEditorDocument* document = m_documentManager.FindDocument(edit.documentId);
	SceneBase* scene = document ? document->GetWorkingScene() : nullptr;
	
	if (!scene)
	{
		CancelTransformEdit();
		return;
	}

	// The preview already applied the final value. Redo uses Execute as usual.
	if (!document->RecordExecutedCommand(std::make_unique<TransformEditCommand>(
		scene, actorGuid, edit.before, after)))
	{
		CancelTransformEdit();
		return;
	}

	m_transformEditTransaction.reset();
	m_sceneViewPanel.ResetTransformGizmo();
}

void EditorApp::CancelTransformEdit()
{
	if (!m_transformEditTransaction)
	{
		return;
	}

	const TransformEditTransaction edit = *m_transformEditTransaction;
	m_transformEditTransaction.reset();
	m_sceneViewPanel.ResetTransformGizmo();

	IEditorDocument* document = m_documentManager.FindDocument(edit.documentId);
	SceneBase* scene = document ? document->GetWorkingScene() : nullptr;
	Actor* actor = scene ? scene->ResolveActor(edit.actorGuid) : nullptr;
	Transform* transform = ResolveSceneTransform(actor);

	if (transform)
	{
		ApplyTransformPreview(*actor, *transform, edit.before);
	}
}

namespace
{
	bool TryApplyCanvasRectDrag(CanvasRectHandle handle, const Vector2& delta,
		const Vector2& parentX, const Vector2& parentY, const Vector2& rectRight, const Vector2& rectDown,
		const RectTransformEditState& before, RectTransformEditState& after)
	{
		after = before;

		if (handle == CanvasRectHandle::Move)
		{
			const auto offset = ResolveCanvasDelta(parentX, parentY, delta);
			if (!offset)
			{
				return false;
			}

			after.anchoredPosition += *offset;
			return ValueValidation::Finite2(after.anchoredPosition);
		}

		const auto offset = ResolveCanvasDelta(rectRight, rectDown, delta);
		if (!offset)
		{
			return false;
		}

		if (handle == CanvasRectHandle::Pivot)
		{
			SetCanvasPivot(after, before.pivot + *offset);
			return ValueValidation::Finite2(after.anchoredPosition);
		}

		if (handle != CanvasRectHandle::Resize)
		{
			return false;
		}

		const Vector2 minimumSize(std::min(before.size.x, 1.0f), std::min(before.size.y, 1.0f));
		after.size = Vector2(
			std::max(minimumSize.x, before.size.x * (1.0f + offset->x)),
			std::max(minimumSize.y, before.size.y * (1.0f + offset->y)));

		if (!ValueValidation::Finite2(after.size))
		{
			return false;
		}

		const Vector2 sizeDelta = after.size - before.size;
		const Vector2 centerShift = (rectRight * (sizeDelta.x / before.size.x) +
			rectDown * (sizeDelta.y / before.size.y)) * 0.5f;
		const auto parentShift = ResolveCanvasDelta(parentX, parentY, centerShift);
		if (!parentShift)
		{
			return false;
		}

		// Preserve the opposite corner and compensate for the engine's pivot offset.
		after.anchoredPosition += *parentShift + Vector2(
			(before.pivot.x - 0.5f) * sizeDelta.x,
			(before.pivot.y - 0.5f) * sizeDelta.y);
		return ValueValidation::Finite2(after.anchoredPosition);
	}

	void ApplyRectTransformPreview(Actor& actor, RectTransform& rect, const RectTransformEditState& state)
	{
		state.ApplyTo(rect);
		actor.FlushTransform();
	}
}

void EditorApp::ApplyCanvasRectGizmo(Actor& actor, RectTransform& rect, const CanvasRectGizmo& gizmo)
{
	if (!m_rectTransformEditTransaction)
	{
		if (gizmo.pressedHandle != CanvasRectHandle::None && gizmo.mouseUV)
		{
			BeginRectTransformEdit(actor, RectTransformEditState::Capture(rect), gizmo);
			CancelViewportPick();
		}
		return;
	}

	const auto& edit = *m_rectTransformEditTransaction;
	const ImVec2 imageMin = m_sceneViewPanel.GetImageMin();
	const ImVec2 imageMax = m_sceneViewPanel.GetImageMax();
	const bool sameImageMin = imageMin.x == edit.imageMin.x && imageMin.y == edit.imageMin.y;
	const bool sameImageMax = imageMax.x == edit.imageMax.x && imageMax.y == edit.imageMax.y;
	const bool sameParentAxes = edit.parentX.NearEqual(gizmo.parentX, 0.00000001f) &&
		edit.parentY.NearEqual(gizmo.parentY, 0.00000001f);
	if (!sameImageMin || !sameImageMax || !sameParentAxes)
	{
		CancelRectTransformEdit();
		return;
	}

	if (gizmo.mouseUV)
	{
		const Vector2 delta = *gizmo.mouseUV - edit.mouseStart;
		RectTransformEditState after;
		const bool valid = TryApplyCanvasRectDrag(edit.handle, delta, edit.parentX, edit.parentY,
			edit.rectRight, edit.rectDown, edit.before, after);
		if (valid && !(after == RectTransformEditState::Capture(rect)))
		{
			ApplyRectTransformPreview(actor, rect, after);
		}
	}

	if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
	{
		EndRectTransformEdit(RectTransformEditState::Capture(rect));
	}
}

void EditorApp::BeginRectTransformEdit(const Actor& actor, const RectTransformEditState& before,
	const CanvasRectGizmo& gizmo)
{
	CancelTransformEdit();

	RectTransformEditTransaction edit;
	edit.documentId = gizmo.document;
	edit.actorGuid = actor.GetGuid();
	edit.canvasGuid = gizmo.canvasGuid;
	edit.parent = actor.GetParentHandle();
	edit.before = before;
	edit.handle = gizmo.pressedHandle;
	edit.mouseStart = gizmo.mouseUV.value_or(Vector2::Zero());
	edit.parentX = gizmo.parentX;
	edit.parentY = gizmo.parentY;
	edit.rectRight = gizmo.outline.corners[1] - gizmo.outline.corners[0];
	edit.rectDown = gizmo.outline.corners[3] - gizmo.outline.corners[0];
	edit.imageMin = m_sceneViewPanel.GetImageMin();
	edit.imageMax = m_sceneViewPanel.GetImageMax();
	m_rectTransformEditTransaction = edit;
}

void EditorApp::EndRectTransformEdit(const RectTransformEditState& after)
{
	const auto& edit = *m_rectTransformEditTransaction;
	if (edit.before == after)
	{
		CancelRectTransformEdit();
		return;
	}

	IEditorDocument* document = m_documentManager.FindDocument(edit.documentId);
	SceneBase* scene = document ? document->GetWorkingScene() : nullptr;
	if (!scene)
	{
		CancelRectTransformEdit();
		return;
	}

	// The last preview already applied the final value.
	if (!document->RecordExecutedCommand(std::make_unique<RectTransformEditCommand>(
		scene, edit.actorGuid, edit.before, after)))
	{
		CancelRectTransformEdit();
		return;
	}

	m_rectTransformEditTransaction.reset();
}

void EditorApp::CancelRectTransformEdit()
{
	if (!m_rectTransformEditTransaction)
	{
		return;
	}

	const auto edit = *m_rectTransformEditTransaction;
	m_rectTransformEditTransaction.reset();

	IEditorDocument* document = m_documentManager.FindDocument(edit.documentId);
	SceneBase* scene = document ? document->GetWorkingScene() : nullptr;
	Actor* actor = scene ? scene->ResolveActor(edit.actorGuid) : nullptr;
	if (RectTransform* rect = ResolveCanvasRect(actor))
	{
		ApplyRectTransformPreview(*actor, *rect, edit.before);
	}
}

CameraInfo EditorApp::BuildViewportCameraInfo(UINT viewportWidth, UINT viewportHeight)
{
	// Avoid zero division and invalid viewport sizes
	if (viewportWidth == 0 || viewportHeight == 0)
	{
		return {};
	}

	EditorViewportContext* viewport = GetActiveViewportContext();

	if (!viewport)
	{
		return {};
	}

	// Decide projection type based on the current viewport mode (Scene or Canvas)

	if (viewport->GetViewMode() == EditorViewportMode::Scene)
	{
		// Use the editor camera's perspective projection for Scene View
		return viewport->GetSceneCamera().GetCamera().GetCameraInfo();
	}

	// From here on, build an orthographic projection for Canvas View
	// based on the canvas reference size and viewport size

	const Vector2 fitExtent = CalculateCanvasViewExtent(viewportWidth, viewportHeight);
	const CanvasViewNavigation& navigation = viewport->GetCanvasNavigation();
	const Vector2 visibleExtent = fitExtent / navigation.zoom;

	CameraInfo cameraInfo{};
	cameraInfo.position = { 0.0f, 0.0f, -1.0f };
	cameraInfo.forward = Vector3::Forward();
	cameraInfo.up = Vector3::Up();

	cameraInfo.viewMatrix =
		Matrix4x4::CreateTranslation(
			{
				-navigation.center.x,
				-navigation.center.y,
				0.0f
			}
		);

	// Create an orthographic projection matrix for the camera
	// based on the calculated view width and height
	cameraInfo.projMatrix =
		Matrix4x4::CreateOrthographic(
			visibleExtent.x,
			visibleExtent.y,
			-1.0f,
			500.0f
		);

	return cameraInfo;
}

ViewportOverlayData EditorApp::BuildViewportOverlayData(
	UINT viewportWidth, UINT viewportHeight, CanvasRectGizmo* canvasGizmo)
{
	ViewportOverlayData overlayData;
	EditorViewportContext* viewport = GetActiveViewportContext();
	EditorSelection* selection = GetActiveSelection();

	SceneBase* activeScene = GetActiveScene();

	if (!viewport || !activeScene || viewportWidth == 0 || viewportHeight == 0)
	{
		return overlayData;
	}

	const bool isCanvasView = viewport->GetViewMode() == EditorViewportMode::Canvas;
	Canvas* editingCanvas = nullptr;
	if (isCanvasView)
	{
		editingCanvas = viewport->GetCanvasEditContext().ResolveCanvas(*activeScene);
		if (!editingCanvas)
		{
			return overlayData;
		}

		SyncCanvasViewNavigation(editingCanvas);
	}

	const CameraInfo cameraInfo = BuildViewportCameraInfo(viewportWidth, viewportHeight);
	const Matrix4x4 viewProjection = cameraInfo.viewMatrix * cameraInfo.projMatrix;

	// Built overlay data for the Canvas View mode
	// In Canvas View, we need to display the editing canvas and ancestor Canvases of the selected Canvas up to the editing canvas
	if (isCanvasView)
	{
		std::vector<Canvas*> breadcrumbPath;

		for (Actor* current = editingCanvas->GetOwner();
			current;
			current = current->GetParent())
		{
			if (Canvas* canvas = current->GetComponentByClass<Canvas>())
			{
				breadcrumbPath.push_back(canvas);
			}
		}

		std::reverse(breadcrumbPath.begin(), breadcrumbPath.end());

		const auto appendBreadcrumb = [&overlayData](Canvas* canvas)
		{
			Actor* canvasActor = canvas ? canvas->GetOwner() : nullptr;

			if (!canvasActor)
			{
				return;
			}

			CanvasBreadcrumbItem item;
			item.canvasActorGuid = canvasActor->GetGuid();
			item.name = canvasActor->GetName();

			overlayData.canvasBreadcrumbs.push_back(std::move(item));
		};

		constexpr size_t kVisibleParentCount = 3;   // Numberof the displaying parent Canvases in the breadcrumb list (excluding the root and editing canvas)
		constexpr size_t kMaxBreadcrumbCanvasCount = kVisibleParentCount + 2;	// Root + parents + editing Canvas

		if (breadcrumbPath.size() <= kMaxBreadcrumbCanvasCount)
		{// Within the limit, display all ancestor Canvases in the breadcrumb list
			for (Canvas* canvas : breadcrumbPath)
			{
				appendBreadcrumb(canvas);
			}
		}
		else
		{// Exceeds the limit, display the root Canvas, ellipsis, and the last few ancestor Canvases in the breadcrumb list
			// Display editing root Canvas
			appendBreadcrumb(breadcrumbPath.front());

			// Omit the middle ancestor Canvases and display ellipsis in the breadcrumb list
			CanvasBreadcrumbItem ellipsis;
			ellipsis.type = CanvasBreadcrumbItemType::Ellipsis;
			ellipsis.name = "...";
			overlayData.canvasBreadcrumbs.push_back(std::move(ellipsis));

			const size_t firstVisibleIndex = breadcrumbPath.size() - (kVisibleParentCount + 1);

			// Display the last few ancestor Canvases in the breadcrumb list
			for (size_t i = firstVisibleIndex; i < breadcrumbPath.size(); i++)
			{
				appendBreadcrumb(breadcrumbPath[i]);
			}
		}

		// Get reference size and inverse matrix of the editing Canvas for transforming world coordinates to the editing canvas's local space
		// The editing canvas is treated as the origin of the Canvas View
		const Vector2 referenceSize = editingCanvas->GetLayoutReferenceSize();
		const Matrix4x4 worldToEditingCanvas = editingCanvas->GetContentWorldMatrix().Inverse();

		const auto appendRect = [&overlayData, &viewProjection](
			const Vector3(&corners)[4], const Matrix4x4& transform, ViewportCanvasRole role)
		{
			overlayData.canvasRects.push_back(ProjectViewportRect(corners, transform * viewProjection, role));
		};

		// Original corners of the editing canvas in its local space, based on its reference size
		const Vector3 editingCorners[4]
		{
			{ -referenceSize.x * 0.5f, -referenceSize.y * 0.5f, 0.0f },
			{ -referenceSize.x * 0.5f,  referenceSize.y * 0.5f, 0.0f },
			{  referenceSize.x * 0.5f,  referenceSize.y * 0.5f, 0.0f },
			{  referenceSize.x * 0.5f, -referenceSize.y * 0.5f, 0.0f }
		};

		// Append the editing root canvas rect to the overlay data with identity transform and role as EditingRoot
		appendRect(editingCorners, Matrix4x4::Identity(), ViewportCanvasRole::EditingRoot);

		// Get the selected actor from the hierarchy panel and find its closest canvas for highlighting in the overlay
		Actor* selectedActor = selection ? selection->ResolveActor(activeScene) : nullptr;
		Canvas* selectedCanvas = CanvasEditContext::FindClosestCanvas(selectedActor);

		// Collect the ancestor canvases of the selected canvas up to the editing canvas
		// for overlay rects if the selected canvas is different from the editing canvas
		if (selectedCanvas && selectedCanvas != editingCanvas && editingCanvas->ContainsCanvas(selectedCanvas))
		{
			std::vector<Canvas*> path;

			// Traverse the hierarchy from the selected canvas up to the editing canvas, collecting all ancestor canvases
			for (Actor* current = selectedCanvas->GetOwner(); current; current = current->GetParent())
			{
				if (Canvas* canvas = current->GetComponentByClass<Canvas>())
				{
					path.push_back(canvas);

					if (canvas == editingCanvas)
					{
						break;
					}
				}
			}

			// Reverse the path to have the editing canvas first and the selected canvas last
			std::reverse(path.begin(), path.end());

			// Append overlay rects for each ancestor canvas in the path,
			// transforming their local rects to world space and then to the editing canvas's local space
			for (size_t i = 1; i < path.size(); i++)
			{
				Actor* canvasActor = path[i]->GetOwner();

				// Get RectTransform of the actor
				RectTransform* rect = canvasActor ? canvasActor->GetComponentByClass<RectTransform>() : nullptr;

				if (!rect)
				{
					continue;
				}

				// World space to editing canvas space transform
				Matrix4x4 transform = rect->GetWorldMatrix() * worldToEditingCanvas;

				// Determine role if the current Canvas is selected or an ancestor for overlay highlighting
				ViewportCanvasRole role =
					(i + 1 == path.size()) ? ViewportCanvasRole::Selected : ViewportCanvasRole::Ancestor;

				// Appending
				appendRect(canvasUnitCorners, transform, role);
			}
		}

		const bool isEditableChild = selectedActor && selectedActor != editingCanvas->GetOwner() &&
			IsActorHierarchyActive(selectedActor);
		const bool isVisibleInCanvas = selectedCanvas && editingCanvas->ContainsCanvas(selectedCanvas) &&
			selectedCanvas->IsHierarchyVisible();
		if (canvasGizmo && isEditableChild && isVisibleInCanvas)
		{
			const RectTransform* rect = ResolveCanvasRect(selectedActor);
			const Matrix4x4 worldToClip = worldToEditingCanvas * viewProjection;
			if (rect && PrepareCanvasRectGizmo(*selectedActor, *rect, worldToClip, *canvasGizmo))
			{
				canvasGizmo->document = m_documentManager.GetActiveDocumentId();
				canvasGizmo->actorGuid = selectedActor->GetGuid();
				canvasGizmo->canvasGuid = editingCanvas->GetOwner()->GetGuid();

				// A selected nested Canvas already has its outline in the list.
				if (selectedActor != selectedCanvas->GetOwner())
				{
					overlayData.canvasRects.push_back(canvasGizmo->outline);
				}
			}
		}

		overlayData.referenceSize = referenceSize;
		overlayData.canvasOrder = editingCanvas->GetSortOrder();
		return overlayData;
	}

	Actor* selectedActor = selection ? selection->ResolveActor(activeScene) : nullptr;
	const auto& actors = activeScene->GetAllActors();
	for (const Actor* actor : actors)
	{
		const auto* light = actor ? actor->GetComponentByClass<SpotLightComponent>() : nullptr;
		if (!light || !IsActorHierarchyActive(actor))
		{
			continue;
		}

		const auto* transform = actor->GetComponentByClass<Transform>();
		if (!transform)
		{
			continue;
		}

		const bool selected = actor == selectedActor;
		const Vector3 position = transform->GetWorldPosition();
		overlayData.spotLights.AppendIcon(viewProjection, position, actor->GetGuid(), selected);
		if (selected)
		{
			Quaternion rotation = transform->GetWorldRotationQuat();
			if (ValueValidation::NormalizeRotation(rotation))
			{
				const Matrix4x4 lightToWorld = Matrix4x4::CreateTRS(position, rotation, Vector3::One());
				const Matrix4x4 lightToClip = lightToWorld * viewProjection;
				overlayData.spotLights.AppendGuides(
					lightToClip, light->GetRange(), light->GetInnerConeAngle(), light->GetOuterConeAngle());
			}
		}
	}

	// Highlight the selected actor's closest Canvas among the world-space outlines.
	Canvas* selectedCanvas = CanvasEditContext::FindClosestCanvas(selectedActor);

	const Vector3 localCorners[4]
	{
		{ -0.5f, -0.5f, 0.0f },
		{ -0.5f,  0.5f, 0.0f },
		{  0.5f,  0.5f, 0.0f },
		{  0.5f, -0.5f, 0.0f }
	};

	// Iterate through all actors in the scene to find world-space canvases and build overlay rects for them
	for (Actor* actor : actors)
	{
		if (!actor || !actor->IsActive() || actor->IsDestroyed())
		{
			continue;
		}

		// Tray to get Canvas component from the current actor
		Canvas* canvas = actor->GetComponentByClass<Canvas>();

		// Check if the canvas exists and is a world-space canvas that is visible in the hierarchy
		if (!canvas || canvas->GetRenderMode() != CanvasRenderMode::WorldSpace || !canvas->IsHierarchyVisible())
		{
			continue;
		}

		// Determine the frame matrix for the canvas based on whether it is a root canvas or a child canvas
		Matrix4x4 frameMatrix;

		if (canvas->IsRootCanvas())
		{// Root Canvas
			const Vector2 referenceSize = canvas->GetLayoutReferenceSize();

			// Scaling the content world matrix (simple TRS matrix ignoring RectTransform property)
			// by the reference size to get the frame matrix for the root canvas
			frameMatrix =
				Matrix4x4::CreateScale({referenceSize.x, referenceSize.y, 1.0f}) * canvas->GetContentWorldMatrix();
		}
		else
		{// Child Canvas
			RectTransform* rectTransform = actor->GetComponentByClass<RectTransform>();

			if (!rectTransform)
			{
				continue;
			}

			// Get the world matrix of the RectTransform which is based on
			// the hierarchy of UI elements and their layout properties
			frameMatrix = rectTransform->GetWorldMatrix();
		}

		ViewportCanvasRect rect;

		// Set the role of the overlay rect based on whether the canvas is the selected canvas or an ancestor
		rect.role = canvas == selectedCanvas
			? ViewportCanvasRole::Selected : ViewportCanvasRole::Ancestor;

		bool isInFrontOfCamera = true;  // Flag to check if the canvas is in front of the camera

		// Transform the local corners of the canvas to world space
		// and then to normalized device coordinates (NDC) for rendering the overlay rect
		for (size_t i = 0; i < 4; i++)
		{
			const Vector3 worldPosition = frameMatrix.TransformPoint(localCorners[i]);
			const Vector3 viewPosition = cameraInfo.viewMatrix.TransformPoint(worldPosition);

			// Avoid mirrored guides when a Canvas is behind or intersects the Editor Camera's near plane.
			if (viewPosition.z <= 0.001f)
			{
				isInFrontOfCamera = false;
				break;
			}

			const Vector3 ndc = viewProjection.TransformPoint(worldPosition);

			rect.corners[i] =
			{
				ndc.x * 0.5f + 0.5f,
				0.5f - ndc.y * 0.5f
			};
		}

		// Add the overlay rect to the overlay data only if the canvas is in front of the camera
		if (isInFrontOfCamera)
		{
			overlayData.worldCanvasRects.push_back(rect);
		}
	}

	return overlayData;
}

void EditorApp::SyncCanvasViewNavigation(const Canvas* editingCanvas)
{
	EditorViewportContext* viewport = GetActiveViewportContext();

	if (!viewport)
	{
		return;
	}

	CanvasViewNavigation& navigation = viewport->GetCanvasNavigation();
	Actor* canvasActor = editingCanvas ? editingCanvas->GetOwner() : nullptr;

	const Guid canvasGuid = canvasActor ? canvasActor->GetGuid() : Guid{};

	// Check if the stored Canvas Guid for manipulation is the same as the current editing canvas.
	if (navigation.canvasActorGuid == canvasGuid)
	{
		return;
	}

	// Reset the canvas view navigation state when switching to a different canvas in the Canvas View mode
	navigation.canvasActorGuid = canvasGuid;
	navigation.center = Vector2::Zero();
	navigation.zoom = 1.0f;
}

Vector2 EditorApp::CalculateCanvasViewExtent(UINT viewportWidth, UINT viewportHeight) const
{
	// Fallback to viewport size if no scene or canvas is available
	Vector2 referenceSize =
	{
		static_cast<float>(viewportWidth),
		static_cast<float>(viewportHeight)
	};

	// Get the reference size of the editing canvas if available
	SceneBase* activeScene = GetActiveScene();
	const EditorViewportContext* viewport = GetActiveViewportContext();

	if (viewport && activeScene)
	{
		Canvas* canvas = viewport->GetCanvasEditContext().ResolveCanvas(*activeScene);

		if (canvas)
		{
			referenceSize = canvas->GetLayoutReferenceSize();
		}
	}

	// Aspect ratiio of the viewport and the reference size of the canvas
	const float viewportAspect = static_cast<float>(viewportWidth) / static_cast<float>(viewportHeight);
	const float canvasAspect = referenceSize.x / referenceSize.y;

	// Calculate the extent which can fit the canvas in the viewport while maintaining the both aspect ratios

	Vector2 extent = referenceSize;

	if (viewportAspect > canvasAspect)
	{// Canvas has a taller aspect ratio than the viewport
		// Set the width when the viewport height is matched to the canvas height
		extent.x = extent.y * viewportAspect;
	}
	else
	{// Canvas has a wider aspect ratio than the viewport
		// Set the height when the viewport width is matched to the canvas width
		extent.y = extent.x / viewportAspect;
	}

	return extent;
}

void EditorApp::ApplySceneNavigationInput(
	const SceneNavigationInput& input,
	float deltaTime)
{
	EditorViewportContext* viewport = GetActiveViewportContext();

	if (!viewport)
	{
		return;
	}

	EditorViewCamera& camera = viewport->GetSceneCamera();

	if (input.lookDeltaPixels.LengthSq() > 0.0f)
	{
		camera.Look(
			input.lookDeltaPixels,
			kLookRadiansPerPixel,
			kMaximumPitchRadians);
	}

	if (input.flyDirection.LengthSq() > 0.0f)
	{
		const float speedMultiplier = input.fastMove ? kFastMoveMultiplier : 1.0f;
		const float distance =
			camera.GetNavigationState().moveSpeed *
			speedMultiplier * deltaTime;

		camera.Fly(input.flyDirection, distance);
	}

	if (input.panDeltaPixels.LengthSq() > 0.0f)
	{
		camera.Pan(
			input.panDeltaPixels,
			kPanDistanceScalePerPixel);
	}

	if (input.orbitDeltaPixels.LengthSq() > 0.0f)
	{
		camera.Orbit(
			input.orbitDeltaPixels,
			kOrbitRadiansPerPixel,
			kMaximumPitchRadians);
	}

	if (input.wheelDelta != 0.0f)
	{
		camera.Dolly(
			input.wheelDelta,
			kDollyDistanceFractionPerStep,
			kMinimumPivotDistance);
	}

	if (input.focusRequested)
	{
		SceneBase* scene = GetActiveScene();

		if (scene)
		{
			const std::optional<EditorCameraFocusBounds> bounds =
				BuildSelectedActorFocusBounds(*scene);

			if (bounds)
			{
				camera.Focus(
					*bounds,
					kFocusPadding,
					kMinimumPivotDistance);
			}
		}
	}
}

std::optional<EditorCameraFocusBounds> EditorApp::BuildSelectedActorFocusBounds(
	SceneBase& scene)
{
	EditorSelection* selection = GetActiveSelection();
	Actor* selectedActor = selection ? selection->ResolveActor(&scene) : nullptr;

	if (!selectedActor || selectedActor->IsDestroyed())
	{
		return std::nullopt;
	}

	Vector3 boundsMin;
	Vector3 boundsMax;
	bool hasBounds = false;

	for (MeshRenderer* renderer : selectedActor->GetComponentsByClass<MeshRenderer>())
	{
		if (!renderer || !renderer->IsVisible() || !renderer->IsConfigured())
		{
			continue;
		}

		const MeshRendererProxy& proxy = renderer->GetRenderProxy();

		if (proxy.common.renderSpace != RenderSpace::World)
		{
			continue;
		}

		Vector3 worldPosition;
		Quaternion worldRotation;
		Vector3 worldScale;

		if (!proxy.common.worldMatrix.Decompose(worldPosition, worldRotation, worldScale))
		{
			continue;
		}

		const float maximumScale = std::max({
			std::abs(worldScale.x),
			std::abs(worldScale.y),
			std::abs(worldScale.z)
		});

		for (const SubmeshRenderTemplate& renderTemplate : renderer->GetRenderTemplates())
		{
			const MeshDesc& mesh = renderTemplate.meshDesc;
			const Matrix4x4 placementWorld = renderTemplate.localToModel * proxy.common.worldMatrix;
			const Vector3 center = placementWorld.TransformPoint(mesh.boundsCenter);
			float scaleSquared = 0;

			for (std::size_t row = 0; row < 3; ++row)
			{
				for (std::size_t column = 0; column < 3; ++column)
				{
					scaleSquared += placementWorld.m[row][column] * placementWorld.m[row][column];
				}
			}

			const float radius = std::max(0.0f, mesh.boundsRadius * std::sqrt(scaleSquared));
			const Vector3 extent(radius);
			const Vector3 sphereMin = center - extent;
			const Vector3 sphereMax = center + extent;

			if (!hasBounds)
			{
				boundsMin = sphereMin;
				boundsMax = sphereMax;
				hasBounds = true;
			}
			else
			{
				boundsMin = boundsMin.Min(sphereMin);
				boundsMax = boundsMax.Max(sphereMax);
			}
		}
	}

	if (!hasBounds)
	{
		return std::nullopt;
	}

	EditorCameraFocusBounds result;
	result.center = (boundsMin + boundsMax) * 0.5f;
	result.radius = (boundsMax - result.center).Length();
	return result;
}

void EditorApp::ApplyCanvasNavigationInput(const CanvasNavigationInput& input, UINT viewportWidth, UINT viewportHeight)
{
	EditorViewportContext* viewport = GetActiveViewportContext();

	if (!viewport)
	{
		return;
	}

	CanvasViewNavigation& navigation = viewport->GetCanvasNavigation();

	// Fitting the viewport to Editing-Root Canvas (No pan and zoom)
	if (input.fitRequested)
	{
		navigation.center = Vector2::Zero();
		navigation.zoom = 1.0f;
		return;
	}

	// Avoid zero division and invalid viewport sizes
	if (viewportWidth == 0 || viewportHeight == 0)
	{
		return;
	}

	// Get the extent without zoom
	const Vector2 fitExtent = CalculateCanvasViewExtent(viewportWidth, viewportHeight);

	// Calculate the extent considering the current zoom level
	const Vector2 currentExtent = fitExtent / navigation.zoom;

	// Calculate center position considering the amount of the pan manipulation
	navigation.center.x -= input.panDeltaPixels.x * currentExtent.x / static_cast<float>(viewportWidth);
	navigation.center.y += input.panDeltaPixels.y * currentExtent.y / static_cast<float>(viewportHeight);

	if (input.wheelDelta == 0.0f)
	{
		return; // End if there is no zoom input
	}

	// Calculate the pivot offset before zooming
	const Vector2 pivotOffsetBefore
	{
		(input.zoomPivotUV.x - 0.5f) * currentExtent.x,
		(0.5f - input.zoomPivotUV.y) * currentExtent.y
	};

	constexpr float kMinZoom = 0.1f;
	constexpr float kMaxZoom = 8.0f;

	// Clamp the new zoom level within the defined range to prevent excessive zooming in or out
	// Use pow() to maintain the feeling of zooming manipulation with the mouse wheel
	// Make the change of zoom level by a wheel step multiplicative
	const float newZoom = std::clamp(navigation.zoom * std::pow(1.1f, input.wheelDelta), kMinZoom, kMaxZoom);

	// The extent after zooming
	const Vector2 newExtent = fitExtent / newZoom;

	// Calculate the pivot offset after zooming
	const Vector2 pivotOffsetAfter
	{
		(input.zoomPivotUV.x - 0.5f) * newExtent.x,
		(0.5f - input.zoomPivotUV.y) * newExtent.y
	};

	// Adjust the center position to keep the zoom pivot point fixed in the viewport
	navigation.center += pivotOffsetBefore - pivotOffsetAfter;

	navigation.zoom = newZoom;
}

void EditorApp::StopAllEditTransactions()
{
	m_inspectorPanel.CancelActiveEdit();
	CancelTransformEdit();
	CancelRectTransformEdit();
}

bool EditorApp::IsPickingContextCurrent(const PickingImage& image)
{
	auto* viewport = GetActiveViewportContext();
	auto* scene = GetActiveScene();

	if (m_editorMode != EditorMode::Edit || !viewport || !scene)
	{
		return false;
	}

	if (m_documentManager.GetActiveDocumentId() != image.document || viewport->GetViewMode() != image.mode)
	{
		return false;
	}

	if (image.mode == EditorViewportMode::Canvas)
	{
		const auto* canvas = viewport->GetCanvasEditContext().ResolveCanvas(*scene);
		const auto* owner = canvas ? canvas->GetOwner() : nullptr;
		const Guid guid = owner ? owner->GetGuid() : Guid{};

		if (image.canvas != guid)
		{
			return false;
		}
	}

	rendering::RenderTargetTextureInfo info;
	const auto result = m_pRenderer->GetRenderTargetTextureInfo(m_editorRenderAssets->PickingTarget(), info);

	return result.IsSuccess() && info.revision == image.output.revision;
}

void EditorApp::RequestViewportPick(const Vector2& uv)
{
	CancelViewportPick();

	if (!m_displayedPickingImage || !IsPickingContextCurrent(*m_displayedPickingImage))
	{
		return;
	}

	const bool validX = std::isfinite(uv.x) && uv.x >= 0.0f && uv.x <= 1.0f;
	const bool validY = std::isfinite(uv.y) && uv.y >= 0.0f && uv.y <= 1.0f;
	const auto* selection = GetActiveSelection();

	if (!validX || !validY || !selection)
	{
		return;
	}

	const auto& output = m_displayedPickingImage->output;

	// Request a readback of the picking texture at the specified UV coordinates
	rendering::TextureReadbackDesc request;
	request.sourceTexture = m_editorRenderAssets->PickingTarget();
	request.expectedSourceRevision = output.revision;
	request.region.x = std::min(static_cast<std::uint32_t>(uv.x * output.width), output.width - 1);
	request.region.y = std::min(static_cast<std::uint32_t>(uv.y * output.height), output.height - 1);
	request.region.width = request.region.height = 1;
	request.timing = rendering::ReadbackTiming::BeforeRendering;

	const auto accepted = m_pRenderer->RequestTextureReadback(request);

	if (!accepted.status.IsSuccess())
	{
		DBG("Editor Renderer: Failed to request picking readback: %s", accepted.status.message.c_str());
		return;
	}

	// Store the pending picking result.
	auto& pending = m_pendingPick.emplace();
	pending.handle = accepted.handle;
	pending.image = std::move(*m_displayedPickingImage);
	pending.selectionAtClick = selection->GetSelectedActorGuid();

	m_displayedPickingImage.reset();
}

void EditorApp::ApplyViewportPick()
{
	if (!m_pendingPick)
	{
		return;
	}

	auto* selection = GetActiveSelection();

	if (!selection ||
		!IsPickingContextCurrent(m_pendingPick->image) ||
		selection->GetSelectedActorGuid() != m_pendingPick->selectionAtClick)
	{
		CancelViewportPick();
		return;
	}

	// Attempt to take the readback result from the renderer for the pending picking request
	rendering::TextureReadbackData data;
	const auto result = m_pRenderer->TryTakeTextureReadback(m_pendingPick->handle, data);

	if (result.state == rendering::ReadbackState::Pending)
	{
		return;
	}

	if (result.state == rendering::ReadbackState::Failed)
	{
		DBG("Editor Renderer: Picking readback failed: %s", result.error.message.c_str());
		CancelViewportPick();
		return;
	}

	// The readback result is now available. Attempt to resolve the picking pixel data to a valid actor GUID.
	Guid guid;
	const bool valid = EditorRenderAssets::ResolvePickingPixel(data, m_pendingPick->image.actors, guid);

	m_pendingPick.reset(); // Ready consumes the Renderer handle.

	if (!valid)
	{
		DBG("Editor Renderer: Picking readback returned invalid pixel data.");
		return;
	}

	if (!guid.IsValid())
	{
		StopAllEditTransactions();
		selection->Clear();
		return;
	}

	// Resolve the picked actor from the active scene and
	// check if it is part of the active hierarchy before selecting it.
	Actor* actor = GetActiveScene()->ResolveActor(guid);

	if (IsActorHierarchyActive(actor))
	{
		StopAllEditTransactions();

		// Select the picked actor in the hierarchy panel
		selection->SelectActor(guid);
	}
}

void EditorApp::CancelViewportPick()
{
	if (m_pendingPick)
	{
		(void)m_pRenderer->ReleaseTextureReadback(m_pendingPick->handle);
		m_pendingPick.reset();
	}
}

bool EditorApp::CheckRenderingResult(const rendering::Result& result)
{
	if (result.IsSuccess())
	{
		return true;
	}

	// Resource preparation failed. Record the stop before queuing WM_QUIT:
	// queued messages cannot stop the current C++ stack from reaching Submit.
	m_renderingStopped = true;
	DBG("Editor Renderer: %s", result.message.c_str());

	if (result.failureKind == rendering::FailureKind::GpuCompletionUnknown)
	{
		ExitProcess(EXIT_FAILURE);
	}

	// Device loss and failed frame preparation end this rendering session.
	// Destructors are safe only when Renderer has known GPU completion.
	PostQuitMessage(EXIT_FAILURE);
	return false;
}
