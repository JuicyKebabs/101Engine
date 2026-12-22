#include "EditorCore/EditorApplicationInstance.h"

#include "Engine/Core/Context/Context.h"
#include "Engine/Core/Debug/Debug.h"
#include "Engine/Core/Path/ExecutablePath.h"
#include "Engine/Core/Path/PathManager.h"
#include "Engine/Core/String/StringEncoding.h"
#include "Engine/Core/Time/Time.h"
#include "Engine/Input/InputManager.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Resource/RenderAssetResources.h"
#include "Engine/Window/Window.h"
#include "Renderer/Renderer.h"
#include "Renderer/Win32WindowOutputDesc.h"
#include "RendererAssets/ShaderVariantCompiler.h"
#include "Rendering/EditorImGuiAdapter.h"
#include "EditorCore/UI/EditorTheme.h"
#include "backends/imgui_impl_win32.h"

#include <cstdlib>
#include <filesystem>
#include <mmsystem.h>
#include <optional>
#include <utility>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

namespace editor::core
{

// Internal state of the EditorApplicationInstance.
// Pimple idiom to hide implementation details from the header file.
struct EditorApplicationInstance::State
{
	// Rendering.
	// Every editor instance has it's own subsystem instances.
	Window window;
	std::unique_ptr<rendering::Renderer> renderer;
	rendering::WindowOutputHandle windowOutput{};
	std::unique_ptr<RenderAssetResources> renderAssets;
	std::unique_ptr<AssetManager> assets;

	// Contexts.
	EngineContext engine;
	std::optional<EditorContext> context;

	// ImGui.
	std::string imguiIniPath;
	bool imguiWin32Initialized = false;
	std::unique_ptr<ui::EditorImGuiAdapter> imguiAdapter;

	// Flags.
	bool timerPeriodActive = false;
	bool moduleInitializationStarted = false;
	bool moduleReceivesMessages = false;
	bool renderingStopped = false;
};

EditorApplicationInstance::EditorApplicationInstance(std::unique_ptr<IEditorModule> module)
	: m_editorModule(std::move(module))
{
}

EditorApplicationInstance::~EditorApplicationInstance() = default;

int EditorApplicationInstance::Run(const EditorLaunchInfo& launchInfo)
{
	if (!m_editorModule || m_settings.targetFPS == 0)
	{
		return EXIT_FAILURE;
	}

	m_state = std::make_unique<State>();
	auto& state = *m_state;
	int exitCode = EXIT_FAILURE;

	try
	{
		if (Initialize(launchInfo))
		{
			state.window.Show();
			state.timerPeriodActive = timeBeginPeriod(1) == TIMERR_NOERROR;

			auto& time = TimeManager::GetInstance();

			// Update interval is calculated based on the target FPS in the given settings.
			const double frameIntervalMs = 1000.0 / m_settings.targetFPS;
			
			DWORD lastFrameTime = timeGetTime();

			while (!state.renderingStopped)
			{
				MSG message{};

				if (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
				{
					if (message.message == WM_QUIT)
					{
						exitCode = static_cast<int>(message.wParam);
						break;
					}

					TranslateMessage(&message);
					DispatchMessageW(&message);

					continue;
				}

				const DWORD now = timeGetTime();

				// Check the passed time since the last frame.
				if (now - lastFrameTime < frameIntervalMs)
				{
					continue;
				}

				lastFrameTime = now;

				// Update only time when the window is minimized.
				if (state.window.IsMinimized())
				{
					time.Update();
					continue;
				}

				const float deltaTime = time.GetDeltaTime();
				time.Update();

				// Tick the editor module.
				Tick(deltaTime);
			}
		}
	}
	catch (...)
	{
		Finalize();
		throw;
	}

	Finalize();

	// Return exit code depending on whether the rendering was stopped or not.
	return state.renderingStopped ? EXIT_FAILURE : exitCode;
}

bool EditorApplicationInstance::Initialize(const EditorLaunchInfo& launchInfo)
{
	auto& state = *m_state;


	//-----------------------------------------------------------------------
	// Initialize the window.
	//-----------------------------------------------------------------------
	Window::InitDesc windowDesc{};
	windowDesc.className = L"101EngineEditorWindow";
	windowDesc.title = launchInfo.windowTitle;
	windowDesc.clientWidth = launchInfo.windowWidth;
	windowDesc.clientHeight = launchInfo.windowHeight;

	windowDesc.messageCallback =
		[this](HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, LRESULT& result)
		{
			auto& state = *m_state;

			if (state.moduleReceivesMessages &&
				m_editorModule->HandleWindowMessage(hwnd, message, wParam, lParam, result))
			{
				return true;
			}

			if (message == WM_CLOSE)
			{
				return false; // Allow the default window close.
			}

			if (state.imguiWin32Initialized &&
				ImGui_ImplWin32_WndProcHandler(hwnd, message, wParam, lParam))
			{
				result = TRUE;
				return true;
			}

			InputManager::GetInstance().ProcessWindowMessage(message, wParam, lParam);

			if (message == WM_KEYDOWN && wParam == VK_ESCAPE)
			{
				SendMessageW(hwnd, WM_CLOSE, 0, 0);
				result = 0;

				return true;
			}

			return false;
		};

	if (!state.window.Initialize(windowDesc))
	{
		return false;
	}

	//-----------------------------------------------------------------------
	// Initialize the renderer.
	//-----------------------------------------------------------------------
	const auto executableDir = GetExecutableDirectory();
	const auto shaderDir = executableDir / L"shaders";

	rendering::RendererConfiguration config;

	// Set the directory of the shader variant bytecode (cache) for the renderer.
	config.shaderVariantBytecode =
		rendering::assets::MakeShaderVariantCompiler(
			executableDir / L"Cache" / L"ShaderVariants");

#ifdef _DEBUG
	config.enableDebugLayer = true;
#endif

	state.renderer = std::make_unique<rendering::Renderer>();

	if (!CheckRenderingResult(state.renderer->Initialize(config)))
	{
		return false;
	}

	//-----------------------------------------------------------------------
	// Create the window output for the renderer.
	//-----------------------------------------------------------------------
	rendering::Win32WindowOutputDesc outputDesc{};
	outputDesc.window = state.window.GetHandle();
	outputDesc.width = state.window.GetWidth();
	outputDesc.height = state.window.GetHeight();

	const auto output = state.renderer->CreateWindowOutput(outputDesc);

	if (!CheckRenderingResult(output.status))
	{
		return false;
	}

	state.windowOutput = output.handle;

	//-----------------------------------------------------------------------
	// Initialize the RenderAssetResources.
	//-----------------------------------------------------------------------
	state.renderAssets = std::make_unique<RenderAssetResources>();

	if (!state.renderAssets->Initialize(*state.renderer, shaderDir))
	{
		return false;
	}

	//-----------------------------------------------------------------------
	// Initialize the AssetManager.
	//-----------------------------------------------------------------------
	state.assets = std::make_unique<AssetManager>();

	const bool asstsInitialized =
		state.assets->Initialize(
			PathManager::Resolve("asset"),
			state.renderer.get(),
			state.renderAssets.get());

	if (!asstsInitialized)
	{
		return false;
	}


	//-----------------------------------------------------------------------
	// Create the EngineContext.
	//-----------------------------------------------------------------------
	state.engine.pRenderer = state.renderer.get();
	state.engine.pRenderAssets = state.renderAssets.get();
	state.engine.pAssetManager = state.assets.get();

	//-----------------------------------------------------------------------
	// Initialize the other engine subsystems.
	//-----------------------------------------------------------------------
	InputManager::GetInstance().Initialize();

	//-----------------------------------------------------------------------
	// Initialize ImGui.
	//-----------------------------------------------------------------------
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	theme::ApplyStyle();

	auto& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
	io.ConfigDpiScaleFonts = true;

	const std::filesystem::path iniPath = PathManager::ResolveW(launchInfo.imguiSettings.layoutDataPath);
	std::error_code directoryError;
	std::filesystem::create_directories(iniPath.parent_path(), directoryError);
	
	if (directoryError)
	{
		DBG("Could not create the ImGui settings directory: %s", directoryError.message().c_str());
	}

	state.imguiIniPath = StringEncoding::WideToUtf8(iniPath.wstring());
	io.IniFilename = state.imguiIniPath.empty() ? nullptr : state.imguiIniPath.c_str();

	theme::LoadFont(io, launchInfo.imguiSettings.fontConfig);

	state.imguiWin32Initialized = ImGui_ImplWin32_Init(state.window.GetHandle());
	if (!state.imguiWin32Initialized)
	{
		return false;
	}

	io.BackendRendererName = "101Engine.Renderer";
	io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
	io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;

	state.imguiAdapter = std::make_unique<ui::EditorImGuiAdapter>(*state.renderer);
	
	if (!CheckRenderingResult(state.imguiAdapter->Initialize(shaderDir)))
	{
		return false;
	}

	io.Fonts->Build();

	state.context.emplace(EditorContext{
		state.engine,
		state.window,
		[this](rendering::RenderTargetTextureHandle texture, ImTextureID& id)
		{
			return CheckRenderingResult(m_state->imguiAdapter->RegisterImage(texture, id));
		},
		[this](const rendering::Result& result)
		{
			return CheckRenderingResult(result);
		}
		});

	state.moduleInitializationStarted = true;

	if (!m_editorModule->Initialize(*state.context) || state.renderingStopped)
	{
		return false;
	}

	state.moduleReceivesMessages = true;
	return true;
}

void EditorApplicationInstance::Tick(float deltaTime)
{
	auto& state = *m_state;

	//--------------------------------------------------------------------
	// Consume the window resize request if there is one.
	//--------------------------------------------------------------------
	Window::Size requestedSize{};

	if (state.window.GetResizeRequest(requestedSize))
	{
		const auto resized =
			state.renderer->ResizeWindowOutput(
				state.windowOutput,
				requestedSize.width,
				requestedSize.height);

		if (!CheckRenderingResult(resized))
		{
			return;
		}

		state.window.CommitResize();
	}

	ImGui_ImplWin32_NewFrame();
	ImGui::NewFrame();

	auto& input = InputManager::GetInstance();
	input.Update();

	//--------------------------------------------------------------------
	// Editor module update and UI rendering.
	//--------------------------------------------------------------------
	m_editorModule->Update(deltaTime);
	
	if (!state.renderingStopped)
	{
		m_editorModule->DrawUI();
	}

	if (state.renderingStopped)
	{
		ImGui::EndFrame();
		return;
	}

	ImGui::Render();

	//--------------------------------------------------------------------
	// Prepare the FrameRenderData for the renderer.
	//--------------------------------------------------------------------
	rendering::FrameRenderData frame;

	// Set the frame time in seconds for the renderer.
	frame.time = static_cast<float>(timeGetTime()) / 1000.0f;

	// Append the editor module's rendering data to the frame.
	const auto sceneResult = m_editorModule->AppendRenderData(frame);

	if (!CheckRenderingResult(sceneResult) || state.renderingStopped)
	{
		return;
	}

	//Prepare the UI overlay view for the renderer.
	rendering::RenderView uiView;
	uiView.id = 100;
	uiView.output = state.windowOutput;			// Out put to the window.
	uiView.kind = rendering::ViewKind::Overlay;	// As an overlay.
	frame.views.push_back(uiView);

	// Append the ImGui draw data to the frame for rendering.
	const auto uiAppended = state.imguiAdapter->Append(*ImGui::GetDrawData(), uiView.id, frame);

	if (!CheckRenderingResult(uiAppended))
	{
		return;
	}

	//--------------------------------------------------------------------
	// Submit the frame render data to the renderer and render the frame.
	//--------------------------------------------------------------------
	// Submit the frame render data to the renderer for processing.
	const auto submission = state.renderer->SubmitFrameRenderData(std::move(frame));

	if (!CheckRenderingResult(submission))
	{
		rendering::RenderResult result;
		result.status = submission;
		m_editorModule->OnFrameRendered(result); // Defaults to NotProcessed.

		return;
	}
	
	// Render the frame.
	const auto result = state.renderer->Render();
	const bool rendered = CheckRenderingResult(result.status);

	// Notify the editor module about the rendering result.
	m_editorModule->OnFrameRendered(result);

	if (rendered)
	{
		// Log any diagnostics from the rendering result.
		for (const auto& diagnostic : result.diagnostics)
		{
			DBG("Editor draw: %s", diagnostic.message.c_str());
		}
	}

	input.Copy();
}

void EditorApplicationInstance::Finalize()
{
	auto& state = *m_state;
	state.moduleReceivesMessages = false;

	if (state.timerPeriodActive)
	{
		timeEndPeriod(1);
		state.timerPeriodActive = false;
	}

	// Release image bindings before the module destroys the SceneView targets.
	if (state.imguiAdapter)
	{
		if (!CheckRenderingResult(state.imguiAdapter->Shutdown()))
		{
			// Continue cleanup when the Renderer can still retire resources safely.
			// CheckRenderingResult is for logging.
		}

		state.imguiAdapter.reset();
	}

	if (state.moduleInitializationStarted)
	{
		state.moduleInitializationStarted = false;
		m_editorModule->Finalize();
	}

	state.context.reset();

	if (state.imguiWin32Initialized)
	{
		ImGui_ImplWin32_Shutdown();
		state.imguiWin32Initialized = false;
	}
		
	if (ImGui::GetCurrentContext())
	{
		ImGui::DestroyContext();
	}

	state.engine = {};
	state.assets.reset();
	state.renderAssets.reset();
	state.renderer.reset();
	state.window.Terminate();
}

bool EditorApplicationInstance::CheckRenderingResult(const rendering::Result& result)
{
	if (result.IsSuccess())
	{
		return true;
	}

	m_state->renderingStopped = true;
	DBG("Editor Renderer: %s", result.message.c_str());

	if (result.failureKind == rendering::FailureKind::GpuCompletionUnknown)
	{
		ExitProcess(EXIT_FAILURE);
	}

	return false;
}

}
