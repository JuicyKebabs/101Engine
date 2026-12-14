#include "RenderPassContext.h"
#include "GraphTextureBinding.h"
#include "DrawCommand.h"
#include "Backend/CommandContext.h"
#include "Backend/DepthTexture.h"

#include <algorithm>

namespace rendering::graph
{

Result RenderPassContext::Reject(const char* reason)
{
	// Set yourself up for failure.
	if (m_status.IsSuccess())
	{
		m_status = {false, reason};
	}

	return m_status;
}

Result RenderPassContext::GetTextureInfo(GraphTextureHandle texture, TextureUse intendedUse, PassTextureInfo& output)
{
	output = {};

	if (!m_status.IsSuccess())
	{
		return m_status;
	}

	// Get description of required resource from graph.
	const auto* desc = m_graph.FindTexture(texture);

	if (!desc)
	{
		return Reject("Context: invalid texture or different Graph.");
	}

	// Get usage of the texture in this pass.
	const auto found = std::find_if(m_pass.uses.begin(), m_pass.uses.end(),
									[texture](const PassTextureUse& item) { return item.texture == texture; });

	if (found == m_pass.uses.end())
	{
		return Reject("Context: texture is not used in this pass.");
	}

	// Requirements for the intended usage must match the declared usage in the compiled pass.
	if (found->use.usage != intendedUse.usage)
	{
		return Reject("Context: requested usage differs from this Pass declaration.");
	}

	// Va;idate required usage.
	if (intendedUse.usage == TextureUsage::ShaderRead)
	{
		const auto requested = static_cast<unsigned>(intendedUse.stages);
		const auto declared = static_cast<unsigned>(found->use.stages);

		if (!IsValidStages(intendedUse.stages) || (requested & ~declared) != 0)
		{
			return Reject("Context: requested shader stages were not declared.");
		}
	}
	else if (intendedUse.stages != ShaderStage::None || intendedUse.usage == TextureUsage::Present)
	{
		return Reject("Context: invalid Pass usage or shader stages.");
	}

	output = {desc->format, desc->width, desc->height, desc->sampleCount, desc->sampleQuality};
	return {};
}

Result RenderPassContext::SelectDepthSlice(GraphTextureHandle texture, std::uint32_t slice)
{
	if (!m_status.IsSuccess())
	{
		return m_status;
	}

	const auto& outputs = m_pass.sequentialDepth;
	if (!m_commands || std::find(outputs.begin(), outputs.end(), texture) == outputs.end())
	{
		return Reject("SelectDepthSlice: texture is not a sequential depth output.");
	}

	const auto* description = m_graph.FindTexture(texture);
	if (slice >= description->arraySize)
	{
		return Reject("SelectDepthSlice: slice is out of range.");
	}

	const auto binding = std::find_if(m_bindings.begin(), m_bindings.end(),
		[texture](const GraphTextureBinding& entry) { return entry.handle == texture; });
	if (binding == m_bindings.end())
	{
		return Reject("SelectDepthSlice: texture binding is unavailable.");
	}

	const auto* depth = std::get_if<backend::DepthTexture*>(&binding->owner);
	if (!depth || !*depth)
	{
		return Reject("SelectDepthSlice: depth owner is unavailable.");
	}

	m_status = m_commands->SetRasterOutput({}, description->width, description->height, (*depth)->Dsv(slice));
	m_depthSelected = m_status.IsSuccess();
	return m_status;
}

Result RenderPassContext::RecordDrawCommands(std::span<const rendering::DrawCommand> commands)
{
	if (!m_status.IsSuccess())
	{
		return m_status;
	}

	if (!m_commands)
	{
		return Reject("RecordDrawCommands: Context has no Draw recorder");
	}

	if (!commands.empty() && !m_pass.sequentialDepth.empty() && !m_depthSelected)
	{
		return Reject("RecordDrawCommands: select a depth slice before recording a draw.");
	}

	for (const auto& command : commands)
	{
		for (const auto& read : command.m_reads)
		{
			PassTextureInfo info;
			auto checked = GetTextureInfo(read.texture, read.use, info);

			if (!checked.IsSuccess())
			{
				return checked;
			}
		}

		auto recorded = m_commands->RecordDraw(command.m_packet);

		if (!recorded.IsSuccess())
		{
			m_status = recorded;
			return m_status;
		}
	}

	return {};
}

Result RenderPassContext::RecordTextureReadback(
	GraphTextureHandle texture,
	const backend::TextureReadbackTransfer& transfer)
{
	if (!m_status.IsSuccess())
	{
		return m_status;
	}

	if (!m_commands || !m_copySource || m_copySource->handle != texture)
	{
		return Reject("RecordTextureReadback: Context has no TextureReadback recorder or source texture mismatch.");
	}

	m_status = m_commands->RecordTextureReadback(m_copySource->Resource(), transfer);
	return m_status;
}

} // namespace rendering::graph
