#include "MaterialEditorModule.h"

bool MaterialEditorModule::Initialize(editor::EditorContext& context)
{
	m_engineContext = &context.engine;

	return true;
}
void MaterialEditorModule::Update(float deltaTime)
{
	// Update logic for the MaterialEditorModule
}
void MaterialEditorModule::DrawUI()
{
	// UI drawing logic for the MaterialEditorModule
}
void MaterialEditorModule::Finalize()
{
	// Finalization logic for the MaterialEditorModule
}
rendering::Result MaterialEditorModule::AppendRenderData(rendering::FrameRenderData& frame)
{
	// Append rendering data specific to the MaterialEditorModule
	return {};
}
void MaterialEditorModule::OnFrameRendered(const rendering::RenderResult&)
{
	// Logic to handle actions after a frame has been rendered
}