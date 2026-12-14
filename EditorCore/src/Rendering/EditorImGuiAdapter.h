#pragma once

#include "Renderer/Renderer.h"
#include "imgui.h"

#include <unordered_map>
#include <filesystem>

namespace editor::ui
{

class EditorImGuiAdapter
{
public:
	explicit EditorImGuiAdapter(rendering::Renderer& renderer) : m_renderer(renderer) {}

	rendering::Result Initialize(const std::filesystem::path& shaderDirectory);
	rendering::Result Shutdown();
	rendering::Result ProcessTexture(ImTextureData& texture);
	rendering::Result RegisterImage(rendering::TextureHandle texture, ImTextureID& identifier);
	rendering::Result RegisterImage(rendering::RenderTargetTextureHandle texture, ImTextureID& identifier);
	rendering::Result Append(const ImDrawData& drawData, rendering::ViewId view, rendering::FrameRenderData& frame);

private:
	struct ImageEntry
	{
		rendering::MaterialHandle material;
		rendering::TextureHandle uploadedTexture;
		bool ownsTexture = false;
	};

	rendering::Result AddImage(
		rendering::MaterialValue source,
		rendering::TextureHandle uploadedTexture,
		bool ownsTexture,
		ImTextureID& identifier);
	rendering::Result CopyTexturePixels(const ImTextureData& texture, std::vector<std::byte>& pixels) const;
	rendering::Result StoreDrawList(const ImDrawList& drawList, const ImDrawData& drawData, std::size_t listIndex);

	rendering::Renderer& m_renderer;
	rendering::ShaderHandle m_vertexShader;
	rendering::ShaderHandle m_pixelShader;
	rendering::PipelineHandle m_pipeline;
	std::unordered_map<ImTextureID, ImageEntry> m_images;
	std::vector<rendering::GeometryHandle> m_geometries;
	ImTextureID m_nextIdentifier = 1;
};

}
