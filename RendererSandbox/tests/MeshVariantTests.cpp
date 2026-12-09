#include "../src/SkinningDemo.h"
#include "../../Editor/src/Rendering/EditorSelectionPassShaders.h"
#include "RendererAssets/ShaderVariantCompiler.h"

#include <algorithm>
#include <cstring>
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

	Check(frameResult.drawnObjects == expectedDraws, "Unexpected draw count.");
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

void VerifyEditorSelection(
	Renderer& renderer,
	RenderTargetTextureHandle sceneTarget,
	const std::filesystem::path& shaders,
	const std::filesystem::path& editorShaders,
	sandbox::SkinningDemo demo)
{
	EditorSelectionPassShaders passes;
	Check(RegisterEditorSelectionPassShaders(renderer, editorShaders, shaders / "MeshVariants", passes));

	RenderTargetTextureDesc description;
	description.width = 256;
	description.height = 256;
	description.format = TextureFormat::RGBA8_UNorm;
	const auto maskTarget = renderer.CreateRenderTargetTexture(description);
	Check(maskTarget.result);

	description.format = TextureFormat::R32_UInt;
	const auto pickingTarget = renderer.CreateRenderTargetTexture(description);
	Check(pickingTarget.result);

	constexpr std::array<std::uint32_t, 2> actorIds{17, 42};
	const auto renderSelection = [&](RenderTargetTextureHandle readTarget)
	{
		FrameRenderData frame;
		RenderView view;
		view.id = 1;
		view.output = sceneTarget;
		sandbox::AppendSkinningDemo(frame, view, demo, 1.0f, 0.7f);
		frame.views.push_back(view);

		// Keep the static mesh and first skinned mesh, which share the Wave material.
		frame.objects.erase(frame.objects.begin());
		frame.objects.resize(actorIds.size());

		AuxiliaryPass picking;
		picking.id = 13;
		picking.sourceViewId = view.id;
		picking.passShader = passes.picking;
		picking.colorOutput = pickingTarget.handle;
		picking.colorLoad = AuxiliaryColorLoad::Clear;
		picking.useSourceDepth = true;

		AuxiliaryPass mask;
		mask.id = 10;
		mask.sourceViewId = view.id;
		mask.passShader = passes.mask;
		mask.colorOutput = maskTarget.handle;
		mask.colorLoad = AuxiliaryColorLoad::Clear;

		for (std::size_t index = 0; index < actorIds.size(); ++index)
		{
			frame.objects[index].castShadow = false;
			frame.objects[index].bounds.reset();

			AuxiliaryDraw draw;
			draw.objectIndex = index;
			mask.draws.push_back(draw);

			MaterialParameter selectionId;
			selectionId.name = "SelectionId";
			selectionId.value = actorIds[index];
			draw.passParameters.overrides.push_back(selectionId);
			picking.draws.push_back(std::move(draw));
		}

		frame.auxiliaryPasses.push_back(std::move(picking));
		frame.auxiliaryPasses.push_back(std::move(mask));
		const std::size_t expectedDraws = actorIds.size() * 3 + 1;
		return ReadFrame(renderer, readTarget, std::move(frame), expectedDraws);
	};

	const auto measureCoverage = [&]()
	{
		const auto ids = renderSelection(pickingTarget.handle);
		const auto mask = renderSelection(maskTarget.handle);
		Check(ids.size() == mask.size() && ids.size() == 256 * 256 * 4, "Unexpected selection readback extent.");

		std::array<std::vector<std::size_t>, actorIds.size()> coverage;
		for (std::size_t offset = 0; offset < ids.size(); offset += sizeof(std::uint32_t))
		{
			std::uint32_t id = 0;
			std::memcpy(&id, ids.data() + offset, sizeof(id));
			const bool masked = mask[offset] != std::byte{0};
			Check(masked == (id != 0), "Picking and SelectionMask cover different pixels.");

			if (id != 0)
			{
				const auto actor = std::find(actorIds.begin(), actorIds.end(), id);
				Check(actor != actorIds.end(), "Picking returned an unknown Actor ID.");
				coverage[actor - actorIds.begin()].push_back(offset / sizeof(id));
			}
		}
		return coverage;
	};

	demo.alphaCutoff = 0.0f;
	demo.amplitude = 0.0f;
	const auto flat = measureCoverage();
	demo.amplitude = 0.24f;
	const auto wave = measureCoverage();
	demo.alphaCutoff = 0.5f;
	const auto masked = measureCoverage();

	for (std::size_t index = 0; index < actorIds.size(); ++index)
	{
		Check(!flat[index].empty() && !wave[index].empty(), "A mesh did not receive its own Actor ID.");
		Check(flat[index] != wave[index], "Selection did not follow wave deformation.");
		Check(!masked[index].empty() && masked[index].size() < wave[index].size(),
			"The alpha cutoff did not remove pixels from both selection passes.");
	}
}

}

int wmain(int argc, wchar_t** argv)
{
	try
	{
		Check(argc == 3, "Pass the absolute runtime and Editor shader directories.");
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
		VerifyEditorSelection(renderer, target.handle, shaders, argv[2], demo);
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
