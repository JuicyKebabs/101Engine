#include "../src/SkinningDemo.h"
#include "RendererAssets/ShaderVariantCompiler.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace
{

using namespace rendering;

void Check(bool succeeded, const std::string& message)
{
	if (!succeeded)
	{
		throw std::runtime_error(message);
	}
}

void Check(const Result& result)
{
	Check(result.IsSuccess(), result.message);
}

std::vector<std::byte> ReadFrame(
	Renderer& renderer, RenderTargetTextureHandle target, FrameRenderData&& frame, std::size_t expectedDraws)
{
	RenderTargetTextureInfo info;
	Check(renderer.GetRenderTargetTextureInfo(target, info));

	TextureReadbackDesc request;
	request.sourceTexture = target;
	request.expectedSourceRevision = info.revision;
	request.region.width = 256;
	request.region.height = 256;
	request.timing = ReadbackTiming::AfterRendering;
	const auto ticket = renderer.RequestTextureReadback(request);
	Check(ticket.status);
	Check(renderer.SubmitFrameRenderData(std::move(frame)));
	const auto frameResult = renderer.Render();
	Check(frameResult.status);
	if (!frameResult.diagnostics.empty())
	{
		throw std::runtime_error(frameResult.diagnostics.front().message);
	}

	Check(frameResult.drawnObjects == expectedDraws, "Unexpected Forward, Shadow or display draw count.");
	TextureReadbackData data;
	const auto polled = renderer.TryTakeTextureReadback(ticket.handle, data);
	Check(polled.error);
	Check(polled.state == ReadbackState::Ready, "Render target readback was not ready.");
	return std::move(data.pixels);
}

std::vector<std::byte> Draw(
	Renderer& renderer, RenderTargetTextureHandle target, const sandbox::SkinningDemo& demo,
	bool castShadow, bool useUnlit = false, std::optional<std::size_t> caster = {})
{
	FrameRenderData frame;
	RenderView view;
	view.output = target;
	sandbox::AppendSkinningDemo(frame, view, demo, 1.0f, 0.7f);
	frame.views.push_back(view);

	if (caster)
	{
		RenderObject selected = std::move(frame.objects[*caster]);
		frame.objects.resize(1);
		frame.objects.push_back(std::move(selected));
	}

	for (auto& object : frame.objects)
	{
		object.castShadow = object.castShadow && castShadow;
	}

	if (useUnlit)
	{
		ShaderMaterialDesc unlit;
		unlit.shader = demo.shaders.unlit;
		unlit.renderSettings.cull = CullMode::None;
		const Vector4 identity{1.0f, 1.0f, 0.0f, 0.0f};
		unlit.parameters = {
			{"BaseColor", Vector4{1.0f, 1.0f, 1.0f, 1.0f}},
			{"UVTransform", identity}, {"LocalQuadTransform", identity},
			{"AlphaCutoff", 0.0f}, {"BaseTexture", demo.texture}};
		const auto material = renderer.RegisterMaterial(unlit);
		Check(material.result);
		frame.objects.back().materialBinding.handle = material.handle;
		frame.objects.back().materialBinding.overrides.clear();
	}

	const std::size_t visibleDraws = frame.objects.size() + 1;
	const auto shadows = std::count_if(frame.objects.begin(), frame.objects.end(),
		[](const auto& object) { return object.castShadow; });
	return ReadFrame(renderer, target, std::move(frame), visibleDraws + shadows);
}

std::size_t DrawAtFrustumEdge(
	Renderer& renderer, RenderTargetTextureHandle target, const sandbox::SkinningDemo& demo,
	bool expandBounds)
{
	FrameRenderData frame;
	RenderView view;
	view.output = target;
	sandbox::AppendSkinningDemo(frame, view, demo, 1.0f, 4.712389f);

	RenderObject object = std::move(frame.objects[1]);
	object.castShadow = false;
	object.world = Matrix4x4::CreateTranslation(Vector3{0.0f, 1.44f, 0.5f});
	object.bounds->center = object.world.TransformPoint(demo.bounds.boundsCenter);
	if (!expandBounds)
	{
		object.bounds->radius = demo.bounds.boundsRadius;
	}

	view.view = Matrix4x4::Identity();
	view.projection = Matrix4x4::Identity();
	frame.directionalLight.reset();
	frame.objects.clear();
	frame.objects.push_back(std::move(object));
	frame.views.push_back(view);

	Check(renderer.SubmitFrameRenderData(std::move(frame)));
	const auto rendered = renderer.Render();
	Check(rendered.status);
	if (!rendered.diagnostics.empty())
	{
		throw std::runtime_error(rendered.diagnostics.front().message);
	}
	return rendered.drawnObjects;
}

void VerifyCustomVertexFactory(
	Renderer& renderer, RenderTargetTextureHandle target, const sandbox::SkinningDemo& demo)
{
	VertexFactoryDesc factory;
	factory.source.logicalPath = "CustomMesh.hlsli";
	factory.source.text = R"(
#include "MeshMaterialInterface.hlsli"
StructuredBuffer<float4> CustomOffset : register(t6);
struct FactoryVertexInput { float3 position : TEXCOORD2; };
MaterialVertex GetMaterialVertex(FactoryVertexInput input)
{
    MaterialVertex vertex;
    vertex.positionOS = input.position + CustomOffset[0].xyz;
    vertex.normalOS = float3(0, 0, 1);
    vertex.uv = float2(0, 0);
    vertex.color = float4(1, 1, 1, 1);
    return vertex;
}
)";
	VertexInputElement position;
	position.semantic = "TEXCOORD";
	position.index = 2;
	position.components = 3;
	position.slot = 5;
	factory.inputLayout.push_back(position);
	const auto registered = renderer.RegisterVertexFactory(factory);
	Check(registered.result);

	const std::array<Vector3, 3> vertices{
		Vector3{-0.6f, -0.6f, 0.5f}, Vector3{0.0f, 0.6f, 0.5f}, Vector3{0.6f, -0.6f, 0.5f}};
	VertexStreamDesc stream;
	stream.slot = 5;
	stream.stride = sizeof(Vector3);
	stream.bytes = std::as_bytes(std::span(vertices));

	GeometryDesc description;
	description.streams = std::span(&stream, 1);
	const auto geometry = renderer.RegisterGeometry(description);
	Check(geometry.result);

	ShaderMaterialDesc materialDesc;
	materialDesc.shader = demo.shaders.unlit;
	materialDesc.renderSettings.cull = CullMode::None;
	const Vector4 identity{1.0f, 1.0f, 0.0f, 0.0f};
	materialDesc.parameters = {
		{"BaseColor", Vector4{1.0f, 0.0f, 0.0f, 1.0f}},
		{"UVTransform", identity}, {"LocalQuadTransform", identity},
		{"AlphaCutoff", 0.0f}, {"BaseTexture", demo.texture}};
	const auto material = renderer.RegisterMaterial(materialDesc);
	Check(material.result);

	StructuredBufferDesc offsetDescription;
	offsetDescription.elementCount = 1;
	offsetDescription.elementStride = sizeof(Vector4);
	const auto offset = renderer.CreateStructuredBuffer(offsetDescription);
	Check(offset.result);
	const std::array<Vector4, 1> offsetValues{ Vector4{0.1f, 0.0f, 0.0f, 0.0f} };
	Check(renderer.UpdateStructuredBuffer(offset.handle, std::as_bytes(std::span(offsetValues))));

	RenderObject object;
	object.geometry = geometry.handle;
	object.materialBinding.handle = material.handle;
	object.vertexFactoryBinding.handle = registered.handle;
	MaterialParameter parameter;
	parameter.name = "CustomOffset";
	parameter.value = offset.handle;
	object.vertexFactoryBinding.overrides.push_back(parameter);

	RenderView view;
	view.output = target;
	view.drawSettings.passShader = demo.shaders.forward;

	FrameRenderData frame;
	frame.objects.push_back(std::move(object));
	frame.views.push_back(view);

	const auto pixels = ReadFrame(renderer, target, std::move(frame), 2);
	constexpr auto center = (128 * 256 + 128) * 4;
	Check(pixels[center] > std::byte{100} && pixels[center + 1] < std::byte{16},
		"Vertex Factory did not draw the triangle from TEXCOORD2 in slot 5.");
}

std::vector<std::size_t> ChangedPixels(std::span<const std::byte> left, std::span<const std::byte> right)
{
	Check(left.size() == right.size() && left.size() == 256 * 256 * 4, "Unexpected readback extent.");
	std::vector<std::size_t> changed;
	for (std::size_t byte = 0; byte < left.size(); byte += 4)
	{
		if (!std::equal(left.begin() + byte, left.begin() + byte + 3, right.begin() + byte))
		{
			changed.push_back(byte / 4);
		}
	}

	return changed;
}

}

int wmain(int argc, wchar_t** argv)
{
	try
	{
		Check(argc == 2, "Pass the absolute shader directory.");
		const std::filesystem::path shaders = argv[1];
		Renderer renderer;
		RendererConfiguration config;
		config.shaderVariantBytecode = assets::MakeShaderVariantCompiler({});
		Check(renderer.Initialize(config));

		sandbox::SkinningDemo demo;
		Check(sandbox::PrepareSkinningDemo(renderer, shaders, demo));

		RenderTargetTextureDesc targetDesc;
		targetDesc.width = 256;
		targetDesc.height = 256;
		const auto target = renderer.CreateRenderTargetTexture(targetDesc);
		Check(target.result);

		// Exercise a single caster of each factory so success cannot depend on the other one.
		for (const std::size_t caster : {std::size_t{1}, std::size_t{2}})
		{
			demo.amplitude = 0.0f;
			const auto flat = Draw(renderer, target.handle, demo, false, false, caster);
			const auto flatShadow = Draw(renderer, target.handle, demo, true, false, caster);
			const auto flatFootprint = ChangedPixels(flat, flatShadow);

			demo.amplitude = 0.24f;
			const auto deformed = Draw(renderer, target.handle, demo, false, false, caster);
			const auto deformedShadow = Draw(renderer, target.handle, demo, true, false, caster);
			const auto deformedFootprint = ChangedPixels(deformed, deformedShadow);

			Check(!ChangedPixels(flat, deformed).empty(), "Amplitude did not move this caster.");
			Check(!flatFootprint.empty() && !deformedFootprint.empty(), "This caster did not cast a shadow.");
			Check(flatFootprint != deformedFootprint, "Shadow did not follow this caster.");
		}

		demo.amplitude = 0.24f;
		const auto wave = Draw(renderer, target.handle, demo, false);
		const auto waveShadow = Draw(renderer, target.handle, demo, true);
		const auto waveFootprint = ChangedPixels(wave, waveShadow);

		demo.alphaCutoff = 0.5f;
		const auto masked = Draw(renderer, target.handle, demo, false);
		const auto maskedShadow = Draw(renderer, target.handle, demo, true);
		const auto maskFootprint = ChangedPixels(masked, maskedShadow);
		Check(!ChangedPixels(wave, masked).empty(), "The alpha cutoff did not affect Forward.");
		Check(!maskFootprint.empty() && maskFootprint.size() < waveFootprint.size(), "The alpha cutoff did not open the shadow.");

		Draw(renderer, target.handle, demo, true, true);
		demo.alphaCutoff = 0.0f;
		Check(DrawAtFrustumEdge(renderer, target.handle, demo, false) == 1,
			"The original bounds did not exercise the frustum edge.");
		Check(DrawAtFrustumEdge(renderer, target.handle, demo, true) == 2,
			"The deformed static mesh was culled at the frustum edge.");
		VerifyCustomVertexFactory(renderer, target.handle, demo);
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
