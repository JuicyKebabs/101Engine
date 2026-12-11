#pragma once

#include "Renderer/FrameRenderData.h"
#include "Renderer/Result.h"

//-----------------------------------------------------
// IEditorModule
// The interface for the editor module implementation.
//-----------------------------------------------------

namespace editor::core
{

class IEditorModule
{
public:
	virtual ~IEditorModule() = default;

	virtual bool Initialize(EditorContext& editorContext) = 0;
	virtual void Update(float deltaTime) = 0;
	virtual void DrawUI() = 0;
	virtual void Finalize() = 0;

	virtual rendering::Result AppendRenderData(rendering::FrameRenderData& frame) = 0;

	virtual void OnFrameRendered(const rendering::RenderResult&) {}

	virtual bool HandleWindowMessage(HWND, UINT, WPARAM, LPARAM, LRESULT&)
	{
		return false;
	}

private:

};

}