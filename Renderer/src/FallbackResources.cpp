// Missing project assets must still be visible even when no external file exists.
// These registrations are private Renderer residents, never Scene-owned handles.
#include "DrawSystem.h"
#include "BuiltinFallbackVS.h"
#include "BuiltinFallbackPS.h"

#include <array>

namespace rendering::detail
{

Result DrawResources::RegisterBuiltinShader(
	std::span<const std::byte> bytecode, ShaderStage stage, ShaderHandle& handle)
{
	ShaderDesc description;
	description.stage = stage;
	description.bytecode = bytecode;
	ResourceRegistrationResult<ShaderHandle> registration = Register(description);

	if (!registration.result.IsSuccess())
	{
		return registration.result;
	}

	handle = registration.handle;
	return {};
}

Result DrawResources::InitializeFallbacks()
{
	// Eight local corners and outward-wound triangles form a conspicuous unit
	// cube. CullNone makes the emergency object readable under mirrored Worlds.
	const std::array<std::array<float, 3>, 8> corners{{{{-0.5f, -0.5f, -0.5f}},
                                                       {{0.5f, -0.5f, -0.5f}},
                                                       {{0.5f, 0.5f, -0.5f}},
                                                       {{-0.5f, 0.5f, -0.5f}},
                                                       {{-0.5f, -0.5f, 0.5f}},
                                                       {{0.5f, -0.5f, 0.5f}},
                                                       {{0.5f, 0.5f, 0.5f}},
                                                       {{-0.5f, 0.5f, 0.5f}}}};

	std::array<MeshVertex, 8> vertices{};

	for (std::size_t index = 0; index < vertices.size(); ++index)
	{
		MeshVertex vertex;

		vertex.position.x = corners[index][0];
		vertex.position.y = corners[index][1];
		vertex.position.z = corners[index][2];

		vertex.uv.x = corners[index][0] + 0.5f;
		vertex.uv.y = corners[index][1] + 0.5f;

		vertex.color.x = 1;
		vertex.color.y = 1;
		vertex.color.z = 1;
		vertex.color.w = 1;

		vertices[index] = vertex;
	}

	const std::array<std::uint32_t, 36> indices{0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
												3, 7, 6, 3, 6, 2, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5};

	GeometryDesc geometryDescription;
	geometryDescription.vertices = vertices;
	geometryDescription.indices = indices;

	auto geometryRegistration = m_geometryResources.Register(geometryDescription);

	if (!geometryRegistration.result.IsSuccess())
	{
		return geometryRegistration.result;
	}

	fallbackGeometry = geometryRegistration.handle;

	// A CPU-generated checker is independent from project paths and decoding.
	const std::array<std::uint8_t, 16> checker{255, 0, 255, 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 0, 255, 255};
	TextureMipDesc mip;
	mip.rowPitch = 8;
	mip.pixels = std::as_bytes(std::span(checker));

	TextureDesc textureDescription;
	textureDescription.width = 2;
	textureDescription.height = 2;
	textureDescription.format = TextureFormat::RGBA8_sRGB;
	textureDescription.mips = std::span(&mip, 1);
	auto textureRegistration = m_textureResources.Register(textureDescription);

	if (!textureRegistration.result.IsSuccess())
	{
		return textureRegistration.result;
	}

	fallbackTexture = textureRegistration.handle;

	ShaderHandle vertexShader;
	Result prepared = RegisterBuiltinShader(
		std::as_bytes(std::span{BuiltinFallbackVS}), ShaderStage::Vertex, vertexShader);

	if (!prepared.IsSuccess())
	{
		return prepared;
	}

	ShaderHandle pixelShader;
	prepared = RegisterBuiltinShader(
		std::as_bytes(std::span{BuiltinFallbackPS}), ShaderStage::Pixel, pixelShader);

	if (!prepared.IsSuccess())
	{
		return prepared;
	}

	PipelineDesc pipelineDescription;
	pipelineDescription.vertexShader = vertexShader;
	pipelineDescription.pixelShader = pixelShader;
	pipelineDescription.depth = DepthMode::Disabled;
	pipelineDescription.cull = CullMode::None;
	ResourceRegistrationResult<PipelineHandle> pipelineRegistration = Register(pipelineDescription);

	if (!pipelineRegistration.result.IsSuccess())
	{
		return pipelineRegistration.result;
	}

	MaterialParameter textureParameter;
	textureParameter.name = "BaseTexture";
	textureParameter.value = fallbackTexture;

	MaterialDesc materialDescription;
	materialDescription.pipeline = pipelineRegistration.handle;
	materialDescription.parameters.push_back(textureParameter);

	// The resident Material can be used with the standard depth-only MeshVS
	// override. Its emergency Geometry must not inherit a missing Sprite's pivot.
	Vector4 identityQuad;
	identityQuad.x = 1;
	identityQuad.y = 1;

	MaterialParameter localQuad;
	localQuad.name = "LocalQuadTransform";
	localQuad.value = identityQuad;
	materialDescription.parameters.push_back(localQuad);

	ResourceRegistrationResult<MaterialHandle> materialRegistration = Register(materialDescription);

	if (!materialRegistration.result.IsSuccess())
	{
		return materialRegistration.result;
	}

	fallbackMaterial = materialRegistration.handle;
	return {};
}

} // namespace rendering::detail
