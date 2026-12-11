#pragma once

#include "EditorLaunchInfo.h"
#include "EditorContext.h"
#include "ExecutionSettings.h"
#include "IEditorModule.h"
#include "Renderer/Result.h"

#include <memory>

namespace editor::core
{

class EditorApplicationInstance
{
public:
	explicit EditorApplicationInstance(std::unique_ptr<IEditorModule> module);
	~EditorApplicationInstance();

	int Run(const EditorLaunchInfo& launchInfo);

private:
	EditorContext m_editorContext;
	std::unique_ptr<IEditorModule> m_editorModule;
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