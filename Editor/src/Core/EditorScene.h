#pragma once
#include "Engine/Scene/SceneBase.h"

// EditorScene
// Minimal SceneBase subclass used by SceneEditorModule. The editor doesn't define
// any game-specific initial setup; scenes are populated either by
// SceneEditorModule::NewScene() (creates a MainCamera-tagged DefaultCamera) or by
// SceneLoader::LoadCandidate() (reads actors from a .scene JSON file).
class EditorScene : public SceneBase
{
};
