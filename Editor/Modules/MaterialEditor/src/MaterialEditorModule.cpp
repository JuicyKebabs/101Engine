#include "MaterialEditorModule.h"
#include "Workflow/MaterialAssetWorkflow.h"
#include "Workflow/MaterialCompileWorkflow.h"
#include "Workflow/MaterialShaderWorkflow.h"

#include "Engine/Core/Context/Context.h"
#include "Engine/Core/Debug/Debug.h"
#include "Engine/Resource/RenderAssetResources.h"
#include "Engine/Window/Window.h"

#include <array>
#include <cstdint>
#include <utility>

namespace
{

constexpr std::uint32_t PreviewSize = 512;
constexpr rendering::ViewId PreviewViewId = 1;
constexpr std::array<float, 4> PreviewClearColor{ 0.025f, 0.025f, 0.025f, 1.0f };

}

bool MaterialEditorModule::Initialize(editor::EditorContext& context)
{
	m_windowHandle = context.window.GetHandle();
	InitializeCallbacks();

	m_engineContext = &context.engine;
	auto& renderer = *m_engineContext->pRenderer;
	const auto& sharedAssets = *m_engineContext->pRenderAssets;

	const auto loaded = m_previewAssets.LoadMaterialEditorAssets(renderer, sharedAssets);

	if (!context.checkRenderingResult(loaded))
	{
		return false;
	}

	// Create the preview render target texture.
	rendering::RenderTargetTextureDesc target{};
	target.width = PreviewSize;
	target.height = PreviewSize;
	target.format = rendering::TextureFormat::RGBA8_sRGB;
	target.optimizedClearColor = PreviewClearColor;

	const auto created = renderer.CreateRenderTargetTexture(target);

	if (!context.checkRenderingResult(created.result))
	{
		return false;
	}

	m_previewTarget = created.handle;



	m_materialGraphPanel.Initialize();


	
	return context.registerImage(m_previewTarget, m_previewImage);
}

void MaterialEditorModule::Update(float)
{
}

void MaterialEditorModule::DrawUI()
{
	m_menuBarCallbacks.canSave = m_editingState.HasAsset();
	m_menuBar.Render(m_menuBarCallbacks);
	m_toolBar.Render(m_toolBarCallbacks);
	m_detailsPanel.Render(
		m_detailsPanelCallbacks,
		m_editingState.GetEditingAsset(),
		*m_engineContext->pAssetManager);
	m_materialGraphPanel.Render(m_materialGraphPanelCallbacks);

	RenderUnsavedAssetModal();

	auto meshType = m_previewState.GetPreviewMeshType();
	const auto input = m_previewPanel.Render(m_previewImage, meshType);
	m_previewState.SetPreviewMeshType(meshType);
	m_previewState.GetCameraControl().UpdateCamera(input.orbitDelta.x, input.orbitDelta.y, input.wheelDelta);
}

bool MaterialEditorModule::HandleWindowMessage(HWND, UINT message, WPARAM, LPARAM, LRESULT& result)
{
	if (message != WM_CLOSE || m_allowWindowClose || !m_editingState.IsDirty())
	{
		return false;
	}

	if (m_pendingAssetAction == PendingAssetAction::None)
	{
		m_pendingAssetAction = PendingAssetAction::CloseWindow;
	}

	result = 0;
	return true;
}

void MaterialEditorModule::RequestAssetAction(PendingAssetAction action)
{
	if (m_pendingAssetAction != PendingAssetAction::None)
	{
		return;
	}

	if (m_editingState.IsDirty())
	{
		m_pendingAssetAction = action;
		return;
	}

	ExecuteAssetAction(action);
}

void MaterialEditorModule::ExecuteAssetAction(PendingAssetAction action)
{
	switch (action)
	{
	case PendingAssetAction::NewHLSLMaterial:
	case PendingAssetAction::NewGraphMaterial:
	{
		const auto mode = action == PendingAssetAction::NewHLSLMaterial
			? ShaderSourceEditMode::HLSL
			: ShaderSourceEditMode::Graph;

		MaterialAssetWorkflow::NewMaterial(m_editingState, mode);

		break;
	}

	case PendingAssetAction::OpenMaterial:
		MaterialAssetWorkflow::OpenMaterial(
			*m_engineContext->pRenderer,
			*m_engineContext->pAssetManager,
			m_editingState,
			m_previewState);

		break;

	case PendingAssetAction::CloseWindow:
		if (PostMessageW(m_windowHandle, WM_CLOSE, 0, 0))
		{
			m_allowWindowClose = true;
		}
		else
		{
			DBG("Material Editor: could not post the confirmed window close.");
		}

		break;

	case PendingAssetAction::None:
		break;
	}
}

void MaterialEditorModule::RenderUnsavedAssetModal()
{
	if (m_pendingAssetAction == PendingAssetAction::None)
	{
		// Nothing is pending.
		// The called action is finished without resolving the unsaved asset modal.
		return;
	}

	constexpr const char* title = "Unsaved Material";

	// Open the modal if it is not already open.
	if (!ImGui::IsPopupOpen(title))
	{
		ImGui::OpenPopup(title);
	}

	const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
	const ImVec2 pivot(0.5f, 0.5f);
	ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, pivot);

	if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}

	// Save: Save the current editing asset and execute the pending action.
	// Discard: Discard the current editing asset and execute the pending action.
	// Cancel: Close the modal and cancel the pending action.
	ImGui::TextUnformatted("Current editing asset is not saved.");
	
	const bool saved =
		ImGui::Button("Save") &&
		MaterialAssetWorkflow::SaveMaterial(*m_engineContext->pAssetManager, m_editingState);
	
	ImGui::SameLine();
	
	const bool discard = ImGui::Button("Discard");
	
	ImGui::SameLine();
	
	const bool cancel = ImGui::Button("Cancel");

	if (saved || discard || cancel)
	{
		ImGui::CloseCurrentPopup();
	}

	ImGui::EndPopup();

	if (cancel)
	{
		// Reset the pending action and clear the pending open path.
		m_pendingAssetAction = PendingAssetAction::None;
		return;
	}

	if (!saved && !discard)
	{
		return;
	}

	// Reset the pending action and execute the pending action.
	const auto action = std::exchange(m_pendingAssetAction, PendingAssetAction::None);
	ExecuteAssetAction(action);
}

rendering::Result MaterialEditorModule::AppendRenderData(rendering::FrameRenderData& frame)
{
	const auto& meshShaders = m_engineContext->pRenderAssets->MeshShaders();

	//-----------------------------------------------------------------------
	// Add the preview view to the frame render data.
	//-----------------------------------------------------------------------
	rendering::RenderView preview{};
	preview.id = PreviewViewId;
	preview.kind = rendering::ViewKind::Scene;
	preview.output = m_previewTarget;
	const auto& camera = std::as_const(m_previewState).GetCameraControl();
	preview.cameraPosition = camera.GetCameraPosition();
	preview.view = camera.CreateLookAtMatrix();
	preview.projection = camera.CreatePerspectiveMatrix();
	preview.drawSettings.passShader = meshShaders.forward;
	preview.clearColor = PreviewClearColor;
	frame.views.push_back(preview);

	//-----------------------------------------------------------------------
	// Update the preview material based on the current editing asset state.
	//-----------------------------------------------------------------------
	if (m_editingState.NeedsPreviewUpdate())
	{
		bool updated = m_previewState.UpdatePreviewMaterial(
			*m_engineContext->pRenderer,
			*m_engineContext->pAssetManager,
			m_engineContext->pRenderAssets->MeshShaders(),
			m_editingState);

		if (updated)
		{
			m_editingState.MarkPreviewUpdated();
		}
		else
		{
			m_editingState.MarkPreviewUpdateFailed();
			DBG("Material Editor: Failed to update the preview material.");
		}
	}

	//-----------------------------------------------------------------------
	// Add the preview mesh to the frame render data.
	//-----------------------------------------------------------------------
	rendering::RenderObject previewMesh{};
	previewMesh.geometry = GetPreviewMeshHandle();

	// Use the default material if the preview material is not yet created or failed to compile.
	auto materialHandle = m_previewState.GetPreviewMaterialHandle();

	if (materialHandle && !m_editingState.IsPreviewUpdateFailed())
	{
		previewMesh.materialBinding.handle = *materialHandle;
		previewMesh.materialBinding.overrides = m_editingState.GetMaterialOverrides(*m_engineContext->pAssetManager);
	}
	else
	{
		previewMesh.materialBinding.handle = m_previewAssets.DefaultMaterial();
	}

	previewMesh.vertexFactoryBinding.handle = meshShaders.staticMesh;
	previewMesh.targetViews.push_back(PreviewViewId);
	frame.objects.push_back(std::move(previewMesh));

	//-----------------------------------------------------------------------
	// Add other render data to the frame render data.
	//-----------------------------------------------------------------------
	frame.lights.directionalLight = m_previewAssets.DefaultDirectionalLight();
	frame.shadowPassShader = meshShaders.shadow;

	return {};
}

void MaterialEditorModule::Finalize()
{
	if (!m_engineContext)
	{
		return;
	}

	auto& renderer = *m_engineContext->pRenderer;

	if (m_previewTarget != rendering::RenderTargetTextureHandle{})
	{
		const auto result = renderer.DestroyRenderTargetTexture(m_previewTarget);
		if (!result.IsSuccess())
		{
			DBG("Material Editor preview target destruction: %s", result.message.c_str());
		}
		m_previewTarget = {};
	}

	m_materialGraphPanel.Finalize();

	m_previewAssets.Finalize(renderer);
	m_previewImage = ImTextureID_Invalid;
	m_engineContext = nullptr;
}

void MaterialEditorModule::InitializeCallbacks()
{
	//-------------------------------------------------------------
	// Menu bar callbacks.
	//-------------------------------------------------------------
	m_menuBarCallbacks.onNewMaterial = [this](ShaderSourceEditMode mode)
	{
		const auto action = mode == ShaderSourceEditMode::HLSL
			? PendingAssetAction::NewHLSLMaterial
			: PendingAssetAction::NewGraphMaterial;

		RequestAssetAction(action);
	};
	m_menuBarCallbacks.onOpenMaterial = [this]()
	{
		RequestAssetAction(PendingAssetAction::OpenMaterial);
	};
	m_menuBarCallbacks.onSaveMaterial = [this]()
	{
		MaterialAssetWorkflow::SaveMaterial(
			*m_engineContext->pAssetManager,
			m_editingState);
	};
	m_menuBarCallbacks.onSaveMaterialAs = [this]()
	{
		MaterialAssetWorkflow::SaveMaterialAs(
			*m_engineContext->pAssetManager,
			m_editingState);
	};
	m_menuBarCallbacks.onOpenMaterialShaderSource = [this]()
	{
		MaterialShaderWorkflow::OpenMaterialShaderSource(
			*m_engineContext->pAssetManager,
			m_editingState);
	};
	m_toolBarCallbacks.onCompileMaterialShader = [this]()
	{
		MaterialShaderWorkflow::OnCompileMaterial(
			*m_engineContext->pAssetManager,
			m_editingState);
	};

	//-------------------------------------------------------------
	// Details panel callbacks.
	//-------------------------------------------------------------
	m_detailsPanelCallbacks.onBlendModeChanged = [this](rendering::BlendMode mode)
	{
		m_editingState.SetBlendMode(mode);
	};
	m_detailsPanelCallbacks.onDepthModeChanged = [this](rendering::DepthMode mode)
	{
		m_editingState.SetDepthMode(mode);
	};
	m_detailsPanelCallbacks.onCullModeChanged = [this](rendering::CullMode mode)
	{
		m_editingState.SetCullMode(mode);
	};
	m_detailsPanelCallbacks.onFillModeChanged = [this](rendering::FillMode mode)
	{
		m_editingState.SetFillMode(mode);
	};
	m_detailsPanelCallbacks.onParameterChanged = [this](std::string name, const MaterialAssetValue& value)
	{
		m_editingState.SetParameterValue(name, value);
	};
}

rendering::GeometryHandle MaterialEditorModule::GetPreviewMeshHandle() const noexcept
{
	switch (m_previewState.GetPreviewMeshType())
	{
	case PreviewMeshType::Quad:
		return m_previewAssets.Quad();
	case PreviewMeshType::Sphere:
		return m_previewAssets.Sphere();
	case PreviewMeshType::Cube:
		return m_previewAssets.Cube();
	default:
		return {};
	}
}
