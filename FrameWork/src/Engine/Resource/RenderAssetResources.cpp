#include "RenderAssetResources.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Core/Debug/Debug.h"

#include <array>
#include <vector>

namespace
{

// Pack the parameters for a textured material into a vector of MaterialParameter values.
std::vector<rendering::MaterialParameter> MakeTexturedParameters(
	rendering::TextureHandle texture,
	const Vector2 & uvScale,
	const Vector2 & uvOffset,
	const Vector2 & pivot,
	bool flipX,
	bool flipY)
{
	Vector4 white = { 1, 1, 1, 1 };
	rendering::MaterialParameter baseColor;
	baseColor.name = "BaseColor";
	baseColor.value = white;

	Vector4 uv;
	uv.x = uvScale.x;
	uv.y = uvScale.y;
	uv.z = uvOffset.x;
	uv.w = uvOffset.y;
	rendering::MaterialParameter uvParameter;
	uvParameter.name = "UVTransform";
	uvParameter.value = uv;

	Vector4 localQuad;
	localQuad.x = flipX ? -1.0f : 1.0f;
	localQuad.y = flipY ? -1.0f : 1.0f;
	localQuad.z = (0.5f - pivot.x) * localQuad.x;
	localQuad.w = (0.5f - pivot.y) * localQuad.y;
	rendering::MaterialParameter localParameter;
	localParameter.name = "LocalQuadTransform";
	localParameter.value = localQuad;

	rendering::MaterialParameter textureParameter;
	textureParameter.name = "BaseTexture";
	textureParameter.value = texture;

	rendering::MaterialParameter alphaCutoff;
	alphaCutoff.name = "AlphaCutoff";
	alphaCutoff.value = 0.0f;

	std::vector<rendering::MaterialParameter> parameters;
	parameters.reserve(5);
	parameters.push_back(baseColor);
	parameters.push_back(uvParameter);
	parameters.push_back(localParameter);
	parameters.push_back(textureParameter);
	parameters.push_back(alphaCutoff);

	return parameters;
}

}

RenderAssetResources::~RenderAssetResources()
{
	Finalize();
}

bool RenderAssetResources::Initialize(
	rendering::Renderer& renderer,
	const std::filesystem::path& absoluteShaderDirectory)
{
	if (m_renderer || !absoluteShaderDirectory.is_absolute())
	{
		return false;
	}

	m_renderer = &renderer;

	try
	{
		const auto meshShaders =
			rendering::assets::RegisterMeshShaderVariants(
				renderer, absoluteShaderDirectory / "MeshVariants",
				m_meshShaders);

		if (!meshShaders.IsSuccess())
		{
			DBG("Mesh shader definitions: %s", meshShaders.message.c_str());
			Finalize();
			return false;
		}

		// Default white texture.
		const std::array<std::byte, 4> whitePixels{
			std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}
		};

		rendering::TextureMipDesc mip;
		mip.pixels = whitePixels;
		mip.rowPitch = 4;

		rendering::TextureDesc whiteDescription;
		whiteDescription.width = 1;
		whiteDescription.height = 1;
		whiteDescription.format = rendering::TextureFormat::RGBA8_sRGB;
		whiteDescription.mips = std::span(&mip, 1);

		auto whiteRegistration = renderer.RegisterTexture(whiteDescription);

		if (!whiteRegistration.result.IsSuccess())
		{
			Finalize();
			return false;
		}

		m_white = whiteRegistration.handle;

		std::array<rendering::MeshVertex, 4> vertices{};

		for (std::size_t index = 0; index < vertices.size(); ++index)
		{
			rendering::MeshVertex vertex;
			vertex.position.x = index % 2 == 0 ? -0.5f : 0.5f;
			vertex.position.y = index < 2 ? 0.5f : -0.5f;

			vertex.normal.z = 1;
			vertex.tangent.x = 1;

			vertex.uv.x = index % 2 == 0 ? 0 : 1;
			vertex.uv.y = index < 2 ? 0 : 1;

			vertex.color.x = 1;
			vertex.color.y = 1;
			vertex.color.z = 1;
			vertex.color.w = 1;

			vertices[index] = vertex;
		}

		const std::array<std::uint32_t, 6> indices{ 0, 1, 2, 1, 3, 2 };
		rendering::GeometryDesc quadDescription;
		quadDescription.vertices = vertices;
		quadDescription.indices = indices;
		auto quadRegistration = renderer.RegisterGeometry(quadDescription);

		if (!quadRegistration.result.IsSuccess())
		{
			Finalize();
			return false;
		}

		m_quad = quadRegistration.handle;
		return true;
	}
	catch (const std::exception& exception)
	{
		DBG("Standard render resources: %s", exception.what());
		Finalize();
		return false;
	}
}

void RenderAssetResources::Finalize() noexcept
{
	if (!m_renderer)
	{
		return;
	}

	// Logical destruction happens before Renderer/Window shutdown. GPU Fence
	// collection remains entirely inside Renderer, including partial startup.

	if (m_quad != rendering::GeometryHandle{})
	{
		const auto result = m_renderer->DestroyGeometry(m_quad);

		if (!result.IsSuccess())
		{
			DBG("Shared Quad destruction: %s", result.message.c_str());
		}
	}

	if (m_white != rendering::TextureHandle{})
	{
		const auto result = m_renderer->DestroyTexture(m_white);

		if (!result.IsSuccess())
		{
			DBG("White Texture destruction: %s", result.message.c_str());
		}
	}

	m_meshShaders = {};
	m_quad = rendering::GeometryHandle{};
	m_white = rendering::TextureHandle{};
	m_renderer = nullptr;
}

rendering::ShaderMaterialDesc RenderAssetResources::MakeMeshMaterial(
	bool screen,
	rendering::TextureHandle texture) const
{
	const Vector2 pivot(0.5f, 0.5f);

	rendering::ShaderMaterialDesc description;
	description.shader = m_meshShaders.lit;
	description.renderSettings.cull = rendering::CullMode::None;
	description.renderSettings.depth = screen ? rendering::DepthMode::Disabled : rendering::DepthMode::ReadWrite;
	description.parameters = MakeTexturedParameters(texture, Vector2::One(), Vector2::Zero(), pivot, false, false);

	return description;
}

rendering::ShaderMaterialDesc RenderAssetResources::MakeQuadMaterial(
	bool screen,
	rendering::TextureHandle texture,
	const Vector2& uvScale,
	const Vector2& uvOffset,
	const Vector2& pivot,
	bool flipX,
	bool flipY) const
{
	rendering::ShaderMaterialDesc description;
	description.shader = m_meshShaders.quad;
	description.renderSettings.blend = rendering::BlendMode::Alpha;
	description.renderSettings.cull = rendering::CullMode::None;
	description.renderSettings.depth = rendering::DepthMode::ReadOnly;

	if (screen)
	{
		description.renderSettings.depth = rendering::DepthMode::Disabled;
	}

	description.parameters = MakeTexturedParameters(texture, uvScale, uvOffset, pivot, flipX, flipY);

	return description;
}
