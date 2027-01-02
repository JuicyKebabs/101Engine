#include "EditorCore/IEditorModule.h"
#include "Core/MaterialEditState.h"
#include "Core/MaterialPreviewState.h"

#include "Rendering/MaterialEditorAssets.h"

#include "Core/EditorCallbacks.h"
#include "UI/PreviewPanel.h"
#include "UI/MenuBar.h"
#include "UI/ToolBar.h"
#include "UI/DetailsPanel.h"
#include "UI/MaterialGraphPanel.h"

//----------------------------------------------------------------------------------
// MaterialEditorModule
// Manages the Material Editor module, including every editor UI and its operations.
//----------------------------------------------------------------------------------

class MaterialEditorModule : public editor::IEditorModule
{
public:
	MaterialEditorModule() = default;
	MaterialEditorModule(const MaterialEditorModule&) = delete;
	MaterialEditorModule& operator=(const MaterialEditorModule&) = delete;

	bool Initialize(editor::EditorContext& context) override;
	void Update(float deltaTime) override;
	void DrawUI() override;
	void Finalize() override;

	rendering::Result AppendRenderData(rendering::FrameRenderData& frame) override;
	bool HandleWindowMessage(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
		LRESULT& result) override;

private:
	MaterialEditState m_editingState;
	HWND m_windowHandle = nullptr;

	EngineContext* m_engineContext = nullptr;
	MaterialEditorAssets m_previewAssets;

	//-----------------------------------------------------------------
	// Pending asset action after unsaved asset modal is resolved.
	//-----------------------------------------------------------------
	enum class PendingAssetAction
	{
		None,
		NewHLSLMaterial,
		NewGraphMaterial,
		OpenMaterial,
		CloseWindow
	};

	PendingAssetAction m_pendingAssetAction = PendingAssetAction::None;
	bool m_allowWindowClose = false;

	//-----------------------------------------------------------------
	// Editor UI and callbacks.
	//-----------------------------------------------------------------
	PreviewPanel m_previewPanel;
	MenuBar m_menuBar;
	MenuBarCallbacks m_menuBarCallbacks;
	ToolBar m_toolBar;
	ToolBarCallbacks m_toolBarCallbacks;
	DetailsPanel m_detailsPanel;
	DetailsPanelCallbacks m_detailsPanelCallbacks;
	MaterialGraphPanel m_materialGraphPanel;
	MaterialGraphPanelCallbacks m_materialGraphPanelCallbacks;

	//-----------------------------------------------------------------
	// Preview rendering and control.
	//-----------------------------------------------------------------
	MaterialPreviewState m_previewState;
	rendering::RenderTargetTextureHandle m_previewTarget{};
	ImTextureID m_previewImage = ImTextureID_Invalid;

private:
	void InitializeCallbacks();
	void RequestAssetAction(PendingAssetAction action);
	void ExecuteAssetAction(PendingAssetAction action);
	void RenderUnsavedAssetModal();

	rendering::GeometryHandle GetPreviewMeshHandle() const noexcept;
};
