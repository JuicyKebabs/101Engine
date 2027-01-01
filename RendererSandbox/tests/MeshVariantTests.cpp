#include "../src/SkinningDemo.h"
#include "../../Editor/Modules/SceneEditor/src/Rendering/EditorSelectionPassShaders.h"
#include "RendererAssets/ShaderVariantCompiler.h"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string_view>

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

void VerifySpotLighting(Renderer& renderer, RenderTargetTextureHandle target, const sandbox::SkinningDemo& demo)
{
	const auto draw = [&](const LightData& lights)
	{
		FrameRenderData frame;
		frame.lights = lights;
		RenderView view;
		view.output = target;
		view.drawSettings.passShader = demo.shaders.forward;
		frame.views.push_back(view);

		RenderObject receiver;
		receiver.geometry = demo.geometry;
		receiver.materialBinding.handle = demo.floorMaterial;
		receiver.vertexFactoryBinding.handle = demo.shaders.staticMesh;
		const Vector3 translation{ 0, 0, 0.5f };
		receiver.world = Matrix4x4::CreateRotationX(-0.3f) * Matrix4x4::CreateTranslation(translation);
		frame.objects.push_back(receiver);
		return ReadFrame(renderer, target, std::move(frame), 2);
	};

	const auto pixelChannel = [](const std::vector<std::byte>& pixels, std::size_t x, std::size_t channel)
	{
		return std::to_integer<int>(pixels[(128 * 256 + x) * 4 + channel]);
	};

	LightData noLights;
	const auto ambientOnly = draw(noLights);
	LightData ambientWithExplicitDirectional;
	DirectionalLight noDirectLight;
	noDirectLight.lightColor = {};
	ambientWithExplicitDirectional.directionalLight = noDirectLight;
	Check(draw(ambientWithExplicitDirectional) == ambientOnly,
		"An absent directional light must preserve ambient without the default white direct contribution.");

	SpotLight redLight;
	redLight.position.z = 1.0f;
	redLight.direction.z = -1.0f;
	redLight.color.x = 1.0f;
	redLight.color.y = 0;
	redLight.color.z = 0;
	redLight.range = 1.25f;
	redLight.innerConeAngleDegrees = 8.0f;
	redLight.outerConeAngleDegrees = 25.0f;
	redLight.castShadows = true;

	LightData spotOnly;
	spotOnly.spotLights.push_back(redLight);
	const auto red = draw(spotOnly);
	Check(pixelChannel(red, 128, 0) > pixelChannel(ambientOnly, 128, 0) + 20 &&
		pixelChannel(red, 128, 1) == pixelChannel(ambientOnly, 128, 1) &&
		pixelChannel(red, 128, 2) == pixelChannel(ambientOnly, 128, 2),
		"The first SpotLight must illuminate only its color channel.");
	Check(pixelChannel(red, 146, 0) > pixelChannel(ambientOnly, 146, 0) &&
		pixelChannel(red, 146, 0) < pixelChannel(red, 128, 0) &&
		pixelChannel(red, 164, 0) == pixelChannel(ambientOnly, 164, 0),
		"SpotLight contribution must fall off between the cone angles and end outside the outer cone.");

	LightData combined = spotOnly;
	SpotLight greenLight = redLight;
	greenLight.color.x = 0;
	greenLight.color.y = 1.0f;
	combined.spotLights.push_back(greenLight);
	DirectionalLight directional;
	directional.lightDirection = { 0, 0, -1, 0 };
	directional.lightColor = { 0, 0, 0.75f, 1 };
	combined.directionalLight = directional;
	const auto mixed = draw(combined);
	Check(pixelChannel(mixed, 128, 0) == pixelChannel(red, 128, 0) &&
		pixelChannel(mixed, 128, 1) > pixelChannel(red, 128, 1) + 20 &&
		pixelChannel(mixed, 128, 2) > pixelChannel(red, 128, 2) + 20,
		"Lambert lighting must sum both SpotLights and the directional contribution.");

	spotOnly.spotLights.front().range = 0.4f;
	const auto outsideRange = draw(spotOnly);
	Check(outsideRange == ambientOnly && draw(noLights) == ambientOnly,
		"Out-of-range and empty SpotLight submissions must match the ambient-only image.");
}

void VerifySpotShadows(Renderer& renderer, RenderTargetTextureHandle target, const sandbox::SkinningDemo& demo)
{
	RenderTargetTextureDesc secondTargetDescription;
	secondTargetDescription.width = 256;
	secondTargetDescription.height = 256;
	const auto secondTarget = renderer.CreateRenderTargetTexture(secondTargetDescription);
	Check(secondTarget.result);

	const auto draw = [&](bool castRed, bool castGreen, float waveAmplitude, bool twoViews, float redOffset = 0)
	{
		FrameRenderData frame;
		frame.time = 1.55f;
		frame.shadowPassShader = demo.shaders.shadow;
		RenderView view;
		view.id = 1;
		view.output = target;
		view.drawSettings.passShader = demo.shaders.forward;
		frame.views.push_back(view);
		if (twoViews)
		{
			view.id = 2;
			view.output = secondTarget.handle;
			frame.views.push_back(view);
		}

		DirectionalLight directional;
		directional.lightDirection = { 0, 0, -1, 0 };
		directional.lightColor = { 0, 0, 0.5f, 1 };
		frame.lights.directionalLight = directional;

		SpotLight red;
		red.position.x = -0.45f + redOffset;
		red.position.z = 1.25f;
		red.direction.z = -1;
		red.color.y = 0;
		red.color.z = 0;
		red.range = 3;
		red.innerConeAngleDegrees = 50;
		red.outerConeAngleDegrees = 60;
		red.castShadows = castRed;
		SpotLight green = red;
		green.position.x = 0.45f;
		green.color.x = 0;
		green.color.y = 1;
		green.castShadows = castGreen;
		frame.lights.spotLights.push_back(red);
		frame.lights.spotLights.push_back(green);

		RenderObject receiver;
		receiver.geometry = demo.geometry;
		receiver.materialBinding.handle = demo.floorMaterial;
		receiver.vertexFactoryBinding.handle = demo.shaders.staticMesh;
		const Vector3 receiverPosition{ 0, 0, 0.5f };
		receiver.world = Matrix4x4::CreateTranslation(receiverPosition);
		frame.objects.push_back(receiver);

		RenderObject caster = receiver;
		caster.materialBinding.handle = demo.material;
		caster.castShadow = true;
		caster.targetViews.push_back(1);
		const Vector3 casterPosition{ 0, 0, 0.75f };
		const Vector3 casterScale{ 0.2f, 0.4f, 1.0f };
		caster.world = Matrix4x4::CreateScale(casterScale) * Matrix4x4::CreateTranslation(casterPosition);
		MaterialParameter amplitude;
		amplitude.name = "WaveAmplitude";
		amplitude.value = waveAmplitude;
		caster.materialBinding.overrides.push_back(amplitude);
		MaterialParameter alphaCutoff;
		alphaCutoff.name = "AlphaCutoff";
		alphaCutoff.value = 0.0f;
		caster.materialBinding.overrides.push_back(alphaCutoff);
		frame.objects.push_back(caster);

		const std::size_t expectedDraws = 4 + castRed + castGreen + (twoViews ? 2 : 0);
		const auto readbackTarget = twoViews ? secondTarget.handle : target;
		return ReadFrame(renderer, readbackTarget, std::move(frame), expectedDraws);
	};

	const auto channel = [](const std::vector<std::byte>& pixels, std::size_t x, std::size_t component)
	{
		return std::to_integer<int>(pixels[(128 * 256 + x) * 4 + component]);
	};

	const auto unshadowed = draw(false, false, 0, false);
	const auto redOnly = draw(true, false, 0, false);
	const auto both = draw(true, true, 0, false);
	Check(channel(redOnly, 157, 0) + 20 < channel(unshadowed, 157, 0) &&
		channel(redOnly, 99, 1) == channel(unshadowed, 99, 1),
		"Enabling the red SpotLight shadow must affect only the red contribution.");
	Check(channel(both, 99, 1) + 20 < channel(redOnly, 99, 1) &&
		channel(both, 157, 0) == channel(redOnly, 157, 0) &&
		channel(both, 128, 0) == channel(unshadowed, 128, 0),
		"Two SpotLights must sample their own depth slices and preserve the unoccluded center.");

	const auto deformed = draw(true, true, 0.35f, false);
	Check(channel(deformed, 157, 0) > channel(both, 157, 0) + 20,
		"Moving the caster through EvaluateVertex must move its SpotLight shadow.");

	const auto movedLight = draw(true, false, 0, false, 0.45f);
	Check(channel(movedLight, 157, 0) > channel(redOnly, 157, 0) + 20 &&
		channel(movedLight, 128, 0) + 20 < channel(redOnly, 128, 0),
		"Moving a SpotLight must rebuild its projection and shadow footprint.");

	const auto otherView = draw(true, true, 0, true);
	Check(channel(otherView, 157, 0) == channel(unshadowed, 157, 0) &&
		channel(otherView, 99, 1) == channel(unshadowed, 99, 1),
		"A Scene View without the caster must not see another View's SpotLight shadow.");

	Check(draw(false, false, 0, false) == unshadowed,
		"Disabling both SpotLight shadows must not sample the previous frame's slices.");
	Check(renderer.DestroyRenderTargetTexture(secondTarget.handle));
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
	frame.lights.directionalLight.reset();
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

void VerifyQuadSelection(
	Renderer& renderer, RenderTargetTextureHandle sceneTarget,
	const std::filesystem::path& shaders, const std::filesystem::path& editorShaders,
	const sandbox::SkinningDemo& demo)
{
	EditorSelectionPassShaders passes;
	Check(RegisterEditorSelectionPassShaders(renderer, editorShaders, shaders / "MeshVariants", passes));

	// Three alpha bands: fully transparent, below the mask threshold, and opaque.
	std::array<std::uint8_t, 8 * 4> texels{};
	constexpr std::array<std::uint8_t, 8> alpha{0, 0, 0, 4, 4, 255, 255, 255};
	for (std::size_t index = 0; index < alpha.size(); ++index)
	{
		texels[index * 4] = 255;
		texels[index * 4 + 3] = alpha[index];
	}

	TextureMipDesc mip;
	mip.pixels = std::as_bytes(std::span(texels));
	mip.rowPitch = static_cast<std::uint32_t>(texels.size());
	TextureDesc textureDesc;
	textureDesc.width = static_cast<std::uint32_t>(alpha.size());
	textureDesc.height = 1;
	textureDesc.format = TextureFormat::RGBA8_UNorm;
	textureDesc.mips = std::span(&mip, 1);
	const auto texture = renderer.RegisterTexture(textureDesc);
	Check(texture.result);

	std::array<MeshVertex, 4> vertices{};
	for (std::size_t index = 0; index < vertices.size(); ++index)
	{
		const bool right = index % 2 != 0;
		const bool bottom = index >= 2;
		auto& vertex = vertices[index];
		vertex.position = Vector3(right ? 0.8f : -0.8f, bottom ? -0.8f : 0.8f, 0.5f);
		vertex.normal.z = 1.0f;
		vertex.uv = Vector2(right ? 1.0f : 0.0f, bottom ? 1.0f : 0.0f);
		vertex.color = Vector4(1, 1, 1, 1);
	}
	constexpr std::array<std::uint32_t, 6> indices{0, 1, 2, 1, 3, 2};
	GeometryDesc geometryDesc;
	geometryDesc.vertices = vertices;
	geometryDesc.indices = indices;
	const auto geometry = renderer.RegisterGeometry(geometryDesc);
	Check(geometry.result);

	const auto addParameter = [](ShaderMaterialDesc& material, const char* name, const auto& value)
	{
		MaterialParameter parameter;
		parameter.name = name;
		parameter.value = value;
		material.parameters.push_back(parameter);
	};

	ShaderMaterialDesc description;
	description.shader = demo.shaders.quad;
	description.renderSettings.blend = BlendMode::Alpha;
	description.renderSettings.depth = DepthMode::ReadOnly;
	description.renderSettings.cull = CullMode::None;
	addParameter(description, "BaseColor", Vector4(1, 1, 1, 1));
	addParameter(description, "UVTransform", Vector4(0.75f, 1, 0.125f, 0));
	addParameter(description, "LocalQuadTransform", Vector4(-1, 1, 0.1f, 0));
	addParameter(description, "BaseTexture", texture.handle);
	addParameter(description, "AlphaCutoff", 0.0f);
	const auto material = renderer.RegisterMaterial(description);
	Check(material.result);

	RenderTargetTextureDesc targetDesc;
	targetDesc.width = 256;
	targetDesc.height = 256;
	targetDesc.format = TextureFormat::R32_UInt;
	const auto picking = renderer.CreateRenderTargetTexture(targetDesc);
	Check(picking.result);
	targetDesc.format = TextureFormat::RGBA8_UNorm;
	const auto mask = renderer.CreateRenderTargetTexture(targetDesc);
	Check(mask.result);

	constexpr std::uint32_t actorId = 77;
	const auto read = [&](RenderTargetTextureHandle output, ViewKind kind)
	{
		RenderView view;
		view.id = 1;
		view.kind = kind;
		view.output = sceneTarget;
		view.drawSettings.passShader = demo.shaders.forward;

		RenderObject quad;
		quad.geometry = geometry.handle;
		quad.materialBinding.handle = material.handle;
		quad.vertexFactoryBinding.handle = demo.shaders.staticMesh;
		quad.tint = Vector4(1, 1, 1, 0.5f);

		AuxiliaryDraw draw;
		MaterialParameter selectionId;
		selectionId.name = "SelectionId";
		selectionId.value = actorId;
		draw.passParameters.overrides.push_back(selectionId);

		AuxiliaryPass pickingPass;
		pickingPass.id = 13;
		pickingPass.sourceViewId = view.id;
		pickingPass.passShader = passes.picking;
		pickingPass.colorOutput = picking.handle;
		pickingPass.colorLoad = AuxiliaryColorLoad::Clear;
		pickingPass.useSourceDepth = kind == ViewKind::Scene;
		if (kind == ViewKind::Overlay)
		{
			pickingPass.stage = AuxiliaryStage::AfterOverlay;
		}
		pickingPass.draws.push_back(draw);

		AuxiliaryPass maskPass = pickingPass;
		maskPass.id = 10;
		maskPass.passShader = passes.mask;
		maskPass.colorOutput = mask.handle;
		maskPass.useSourceDepth = false;
		maskPass.draws.front().passParameters.overrides.clear();

		FrameRenderData frame;
		frame.views.push_back(view);
		frame.objects.push_back(quad);
		frame.auxiliaryPasses.push_back(pickingPass);
		frame.auxiliaryPasses.push_back(maskPass);
		const std::size_t expectedDraws = kind == ViewKind::Scene ? 4 : 3;
		return ReadFrame(renderer, output, std::move(frame), expectedDraws);
	};

	for (const auto kind : {ViewKind::Scene, ViewKind::Overlay})
	{
		const auto ids = read(picking.handle, kind);
		const auto coverage = read(mask.handle, kind);
		const auto pixel = [](std::size_t x) { return (128 * 256 + x) * 4; };
		const auto idAt = [&](std::size_t x)
		{
			std::uint32_t id = 0;
			std::memcpy(&id, ids.data() + pixel(x), sizeof(id));
			return id;
		};
		const auto maskedAt = [&](std::size_t x) { return coverage[pixel(x)] > std::byte{0}; };
		Check(idAt(65) == actorId && maskedAt(65), "The reflected opaque texels should be pickable and outlined.");
		Check(idAt(140) == actorId && !maskedAt(140), "Low alpha should be pickable without an outline.");
		Check(idAt(182) == actorId && !maskedAt(182), "Selection did not use the cropped UV coordinates.");
		Check(idAt(215) == 0 && !maskedAt(215), "Zero alpha should be excluded by both passes.");
		Check(idAt(246) == 0 && !maskedAt(246), "Selection extended beyond the transformed quad.");
	}
}

}

int wmain(int argc, wchar_t** argv)
{
	try
	{
		Check(argc == 3, "Pass the shader directory and either the Editor shader directory or --package.");
		const std::filesystem::path shaders = argv[1];
		const bool packaged = std::wstring_view(argv[2]) == L"--package";
		Renderer renderer;
		RendererConfiguration config;
		if (packaged)
		{
			config.shaderVariantBytecode = assets::MakePackagedShaderVariantReader(shaders / "PackagedVariants");
		}
		else
		{
			config.shaderVariantBytecode = assets::MakeShaderVariantCompiler({});
		}
		Check(renderer.Initialize(config));

		sandbox::SkinningDemo demo;
		Check(sandbox::PrepareSkinningDemo(renderer, shaders, demo));

		RenderTargetTextureDesc targetDesc;
		targetDesc.width = 256;
		targetDesc.height = 256;
		const auto target = renderer.CreateRenderTargetTexture(targetDesc);
		Check(target.result);

		VerifySpotLighting(renderer, target.handle, demo);
		VerifySpotShadows(renderer, target.handle, demo);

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
		if (!packaged)
		{
			VerifyCustomVertexFactory(renderer, target.handle, demo);
			VerifyEditorSelection(renderer, target.handle, shaders, argv[2], demo);
			VerifyQuadSelection(renderer, target.handle, shaders, argv[2], demo);
		}
		return 0;
	}
	catch (const std::exception& error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
