#pragma once

#include "Renderer/FrameRenderData.h"
#include "Graph/RenderPass.h"

#include <optional>
#include <span>

namespace rendering::backend
{
class DepthTexture;
}

namespace rendering
{

struct Extent2D
{
	std::uint32_t width = 0;
	std::uint32_t height = 0;
};

struct PlannedDraw
{
	std::size_t objectIndex = 0;
	DrawSettings settings;
};

struct ShadowInputs
{
	backend::DepthTexture* directionalTexture = nullptr;	// Depth texture for directional light shadows.
	backend::DepthTexture* spotTexture = nullptr;			// Depth texture for spot light shadows (Slices the single depth texture into multiple spot light shadows).
	Matrix4x4 viewProjection = Matrix4x4::Identity();
	bool enabled = false;
};

inline constexpr std::uint32_t kSpotShadowResolution = 1024;
inline constexpr std::uint32_t kMaxSpotShadowSlices = 4;

struct SpotShadowView
{
	std::size_t lightIndex = 0;	// Index into FrameRenderData::spotLights.
	Matrix4x4 view;
	Matrix4x4 projection;
	Matrix4x4 viewProjection;
};

struct PlannedShadowView
{
	RenderView renderView;
	std::vector<PlannedDraw> draws;	// Reference and settings for every object drawn in this shadow view.
	backend::DepthTexture* depth = nullptr;
	std::uint32_t slice = 0;
	Extent2D extent;
};

// Pass-local borrows. The owning frame and plan outlive declaration/recording.
struct PassRecordingInputs
{
	const RenderView* view = nullptr;
	const RenderView* billboardSource = nullptr;
	ShadowInputs shadow;
	ViewId viewId = 0;
	std::string passName;
	bool shadowPass = false;
	std::optional<Extent2D> extentOverride;
	Extent2D extent;
	Viewport viewport;
};

struct PlannedPass
{
	std::size_t sourceViewIndex = 0;
	RenderView renderView;
	std::string name;
	std::vector<PlannedDraw> draws;
	std::vector<PlannedShadowView> shadowViews;
	backend::DepthTexture* depth = nullptr;
	ShadowInputs shadow;
	std::optional<graph::AttachmentLoadOp> colorLoad;
	std::optional<graph::AttachmentLoadOp> depthLoad;
};

PassRecordingInputs MakePassRecordingInputs(const FrameRenderData& frame, const PlannedPass& pass);
PassRecordingInputs MakeShadowRecordingInputs(
	const FrameRenderData& frame, const PlannedPass& pass, const PlannedShadowView& shadowView);

template<class Pass, class Operation>
Result ForEachPassDrawList(const FrameRenderData& frame, Pass& pass, Operation operation)
{
	if (pass.shadowViews.empty())
	{
		return operation(MakePassRecordingInputs(frame, pass), pass.draws);
	}

	for (auto& shadowView : pass.shadowViews)
	{
		const auto inputs = MakeShadowRecordingInputs(frame, pass, shadowView);
		const Result result = operation(inputs, shadowView.draws);
		if (!result.IsSuccess())
		{
			return result;
		}
	}

	return {};
}

} // namespace rendering
