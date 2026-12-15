#include "EditorCore/IEditorModule.h"
#include "Engine/Resource/MaterialAsset.h"

#include <filesystem>

struct MaterialAssetState
{

};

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
	void OnFrameRendered(const rendering::RenderResult&) override;

private:
	EngineContext* m_engineContext = nullptr;

	// Directory where material assets are stored.
	// Store the directory path when the user opens the Material Editor with a material asset.
	// Make this empty when the new material asset is created on the fly.
	// (Force user to determine the directory when saving the new material asset.)
	std::filesystem::path m_materialAssetDirectory;	

	MaterialAsset m_savedAssetState;	// The saved state of the material asset file. Updated when the asset is opened and saved.
	MaterialAsset m_editingAssetState;	// The current state of the material asset being edited (For preview and diff comparison).
};