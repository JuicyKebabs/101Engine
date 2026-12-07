#pragma once

#include "DrawPlan.h"
#include "Renderer/ShaderVariants.h"

namespace rendering::detail
{
class FrameDrawContext;
class DrawResources;
struct ShaderVariantRequest;
}
namespace rendering::graph
{
class RenderGraph;
}

namespace rendering
{

bool SameViewOutput(const ViewOutput& left, const ViewOutput& right) noexcept;
Result ValidateViewStructure(const FrameRenderData& frame);

void CollectFrameVariantRequests(
	const FrameRenderData& frame,
	detail::DrawResources& resources,
	std::vector<detail::ShaderVariantRequest>& requests);

class FrameRenderer
{
public:
	Result SelectViewDraws(
		const FrameRenderData& frame, const PassRecordingInputs& pass,
		detail::FrameDrawContext& context, std::vector<std::size_t>& indices) const;

	Result BuildPassPlan(
		FrameRenderData& frame,
		detail::FrameDrawContext& context,
		std::vector<PlannedPass>& lists) const;

	Result BuildRenderPasses(
		const FrameRenderData& frame, detail::FrameDrawContext& context,
		const std::vector<PlannedPass>& lists, graph::RenderGraph& graph) const;

private:
	Result AddStepPass(
		const FrameRenderData& frame, const PlannedPass& list, detail::FrameDrawContext& context,
		graph::RenderGraph& graph) const;
};

} // namespace rendering
