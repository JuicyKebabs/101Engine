#pragma once

//----------------------------------------------------------------------
// ExecutionSettings
// The settings for the processing of this editor application instance.
//----------------------------------------------------------------------

namespace editor::core
{

// Notion: This setting is not available
// in the current prototype imnplementation.
enum class RenderMode
{
	RealTime,
	OnDemand,
	Suspended
};

struct ExecutionSettings
{
	bool enableSceneUpdate = true;
	bool enableBehavior = false;
	bool enableCollision = false;
	bool enableRendering = true;

	RenderMode renderMode = RenderMode::RealTime;

	uint32_t targetFPS = 60;
};

}