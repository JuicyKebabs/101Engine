#pragma once

#include "EditorLaunchInfo.h"
#include "EditorContext.h"
#include "ExecutionSettings.h"
#include "IEditorModule.h"
#include "Renderer/Result.h"

#include <memory>

//---------------------------------------------------------------------------------------------
// EditorApplicationInstance class
// Common entry point for all editor modules.
// Process the unique module implementation in the main loop and handle window messages.
// This considering the every editor module is driven on the 101Engine framework and Renderer.
//---------------------------------------------------------------------------------------------

namespace editor::core
{

class EditorApplicationInstance
{
public:
	explicit EditorApplicationInstance(std::unique_ptr<IEditorModule> module);
	~EditorApplicationInstance();

	int Run(const EditorLaunchInfo& launchInfo);

private:
	std::unique_ptr<IEditorModule> m_editorModule;	// This has the concrete implementation of the editor.
	ExecutionSettings m_settings;

	struct State;
	std::unique_ptr<State> m_state;

private:
	bool Initialize(const EditorLaunchInfo& launchInfo);
	void Tick(float deltaTime);
	void Finalize();

	bool CheckRenderingResult(const rendering::Result& result);

};

}
