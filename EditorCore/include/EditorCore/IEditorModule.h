#pragma once

#include "Renderer/FrameRenderData.h"
#include "Renderer/RenderResult.h"
#include "EditorContext.h"

#include <Windows.h>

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

	// Create the FrameRenderData for the current frame.
	// The editor module can append its own rendering data to the frame.
	virtual rendering::Result AppendRenderData(rendering::FrameRenderData& frame) = 0;

	virtual void OnFrameRendered(const rendering::RenderResult&) {}

	virtual bool HandleWindowMessage(HWND, UINT, WPARAM, LPARAM, LRESULT&)
	{
		return false;
	}

private:

};

}
