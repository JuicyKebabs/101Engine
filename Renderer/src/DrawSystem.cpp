#include "DrawSystem.h"
#include "Backend/ApiResult.h"
#include "Backend/PipelineGpu.h"
#include "Math/Finite.h"
#include "Failure.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <memory>
#include <type_traits>

namespace rendering::detail
{

namespace
{

Result ValidateLight(const DirectionalLight& light)
{
	if (!Finite(light.lightDirection) || !Finite(light.lightColor) || !Finite(light.ambient))
	{
		return {false, "ValidateLight: non-finite parameters."};
	}

	const auto& direction = light.lightDirection;

	const float lengthSquared = direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2];

	if (lengthSquared < 1e-12f)
	{
		return {false, "ValidateLight: direction is too small."};
	}

	return {};
}

Result ValidateLight(const SpotLight& light)
{
	if (!Finite(light.position) || !Finite(light.direction) || !Finite(light.color))
	{
		return Fail("ValidateFrameInputs: SpotLight position, direction and color must be finite.");
	}

	const float directionLengthSquared = light.direction.Dot(light.direction);
	if (std::abs(directionLengthSquared - 1.0f) > 1e-4f)
	{
		return Fail("ValidateFrameInputs: SpotLight direction must have unit length.");
	}

	const bool nonnegativeColor = light.color.x >= 0 && light.color.y >= 0 && light.color.z >= 0;
	const bool nonnegativeIntensity = std::isfinite(light.intensity) && light.intensity >= 0;
	if (!nonnegativeColor || !nonnegativeIntensity)
	{
		return Fail("ValidateFrameInputs: SpotLight color and intensity must be finite and nonnegative.");
	}

	const bool validRange = std::isfinite(light.range) && light.range > 0;
	const bool validNearPlane = light.shadowNearPlane > 0 && light.shadowNearPlane < light.range;
	if (!validRange || !validNearPlane)
	{
		return Fail("ValidateFrameInputs: SpotLight requires finite distances with 0 < shadow near plane < range.");
	}

	const bool validConeAngles = light.innerConeAngleDegrees >= 0 &&
		light.innerConeAngleDegrees < light.outerConeAngleDegrees && light.outerConeAngleDegrees < 90;
	if (!validConeAngles)
	{
		return Fail("ValidateFrameInputs: SpotLight requires 0 <= inner angle < outer angle < 90 degrees.");
	}

	if (!std::isfinite(light.shadowBias) || light.shadowBias < 0)
	{
		return Fail("ValidateFrameInputs: SpotLight shadow bias must be finite and nonnegative.");
	}

	return {};
}

Result ValidatePipelineDesc(const PipelineDesc& desc)
{
	if (desc.blend != BlendMode::Opaque && desc.blend != BlendMode::Alpha)
	{
		return {false, "ValidatePipelineDesc: unsupported blend mode."};
	}

	if (desc.depth != DepthMode::Disabled && desc.depth != DepthMode::ReadOnly && desc.depth != DepthMode::ReadWrite)
	{
		return {false, "ValidatePipelineDesc: unsupported depth mode."};
	}

	if (desc.cull != CullMode::None && desc.cull != CullMode::Back && desc.cull != CullMode::Front)
	{
		return {false, "ValidatePipelineDesc: unsupported cull mode."};
	}

	if (desc.fill != FillMode::Solid && desc.fill != FillMode::Wireframe)
	{
		return Fail("ValidatePipelineDesc: unsupported fill mode.");
	}

	if (desc.blend == BlendMode::Alpha && desc.depth == DepthMode::ReadWrite)
	{
		return {false, "ValidatePipelineDesc: Transparent Pipeline must disable Depth writes."};
	}

	return {};
}

// Validate that the vertex shader outputs match the pixel shader inputs for all non-system value semantics.
Result ValidateShaderLink(const ShaderContent& vertex, const ShaderContent* pixel)
{
	if (!pixel)
	{
		return {};
	}

	Microsoft::WRL::ComPtr<ID3D12ShaderReflection> vertexReflection;
	const HRESULT vertexResult = CreateShaderReflection(vertex.bytecode, vertexReflection);

	if (FAILED(vertexResult))
	{
		return backend::MakeApiFailure("ValidateShaderLink: CreateShaderReflection (vertex DXIL)", vertexResult);
	}

	Microsoft::WRL::ComPtr<ID3D12ShaderReflection> pixelReflection;
	const HRESULT pixelResult = CreateShaderReflection(pixel->bytecode, pixelReflection);

	if (FAILED(pixelResult))
	{
		return backend::MakeApiFailure("ValidateShaderLink: CreateShaderReflection (pixel DXIL)", pixelResult);
	}

	// Retrieve the shader descriptions for both vertex and pixel shaders.
	D3D12_SHADER_DESC vertexDesc{};

	if (FAILED(vertexReflection->GetDesc(&vertexDesc)))
	{
		return {false, "ValidateShaderLink: Vertex shader reflection description failed."};
	}

	D3D12_SHADER_DESC pixelDesc{};

	if (FAILED(pixelReflection->GetDesc(&pixelDesc)))
	{
		return {false, "ValidateShaderLink: Pixel shader reflection description failed."};
	}

	// Helper function to convert semantic names to uppercase for case-insensitive comparison.
	auto canonical = [](const char* name)
	{
		std::string nameStr = name;

		for (char& character : nameStr)
		{
			character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
		}

		return nameStr;
	};

	// Iterate through each input parameter of the pixel shader.
	for (UINT i = 0; i < pixelDesc.InputParameters; ++i)
	{
		// Get and validate the input parameter description of the pixel shader for the current index.
		D3D12_SIGNATURE_PARAMETER_DESC input{};

		if (FAILED(pixelReflection->GetInputParameterDesc(i, &input)))
		{
			return {false, "ValidateShaderLink: Pixel shader linkage lookup failed"};
		}

		if (!input.ReadWriteMask ||
			(input.SystemValueType != D3D_NAME_UNDEFINED && input.SystemValueType != D3D_NAME_POSITION))
		{
			continue;
		}

		bool match = false;

		// Iterate through each output parameter of the vertex shader.
		for (UINT j = 0; j < vertexDesc.OutputParameters; ++j)
		{
			// Get and validate the output parameter description of the vertex shader for the current index.
			D3D12_SIGNATURE_PARAMETER_DESC output{};

			if (FAILED(vertexReflection->GetOutputParameterDesc(j, &output)))
			{
				return {false, "ValidateShaderLink: Vertex shader linkage lookup failed"};
			}

			// Check if the semantic names, indices, component types, and read/write masks
			// match between the vertex shader output and pixel shader input.
			if (canonical(input.SemanticName) == canonical(output.SemanticName) &&
				input.SemanticIndex == output.SemanticIndex && input.ComponentType == output.ComponentType &&
				(input.ReadWriteMask & ~output.Mask) == 0)
			{
				match = true;
			}
		}

		if (!match)
		{
			return {false, "ValidateShaderLink: VS/PS semantic mismatch: " + std::string(input.SemanticName)};
		}
	}

	return {};
}

// Explicit procedural input must not conceal a missing/destroyed Mesh.
// For indexed Geometry validate actual selected index + signed baseVertex using widened arithmetic.
// An in-range Index Buffer slice alone cannot guarantee that Vertex Buffer references are in range.
Result ValidateGeometrySelection(const RenderObject& object, const DrawInputs& inputs)
{
	// Validation for provedural (no VB).
	if (object.procedural)
	{
		if (object.geometry != GeometryHandle{} || object.procedural->vertexCount == 0)
		{
			return Fail("Procedural drawing requires an explicit count and no GeometryHandle.");
		}

		const bool usesRangeOffset = object.drawRange.first != 0 || object.drawRange.baseVertex != 0;

		if (usesRangeOffset || object.drawRange.count != 0)
		{
			return Fail("Procedural drawing takes its count from ProceduralGeometry only.");
		}

		if (!inputs.vertexShader->metadata.vertexInputs.empty())
		{
			return Fail("Procedural drawing cannot satisfy Vertex Buffer inputs.");
		}

		return {};
	}

	const auto& geometry = inputs.geometry->cpuData;
	const auto& vertexInputs = inputs.vertexShader->metadata.vertexInputs;

	for (const ShaderVertexInput& input : vertexInputs)
	{
		const auto* element = backend::FindVertexInputElement(inputs.pipeline->desc.inputLayout, input);
		const std::string name = input.semantic + std::to_string(input.index);

		if (!element)
		{
			return Fail("Vertex Shader input " + name + " is not in the Pipeline input layout.");
		}

		const auto stream = std::find_if(
			geometry.streams.begin(), geometry.streams.end(),
			[element](const auto& candidate) { return candidate.slot == element->slot; });

		if (stream == geometry.streams.end())
		{

			return Fail("Vertex Shader input " + name + " is not satisfied by any Geometry stream.");
		}

		if (element->offset + element->components * 4 > stream->stride)
		{
			return Fail("Vertex Shader input " + name + " exceeds the Geometry stream stride.");
		}
	}

	const bool indexed = !geometry.indices.empty();
	const std::size_t availableCount = indexed ? geometry.indices.size() : geometry.vertexCount;

	if (object.drawRange.first > availableCount)
	{
		return Fail("Draw range starts beyond the Geometry.");
	}

	const std::size_t remainingCount = availableCount - object.drawRange.first;
	const std::size_t selectedCount = object.drawRange.count == 0 ? remainingCount : object.drawRange.count;

	if (selectedCount == 0 || selectedCount > remainingCount)
	{
		return Fail("Draw range is empty or exceeds the Geometry.");
	}

	if (!indexed && object.drawRange.baseVertex != 0)
	{
		return Fail("Base vertex is only supported for indexed Geometry.");
	}

	if (indexed)
	{
		for (std::size_t index = 0; index < selectedCount; ++index)
		{
			const std::uint32_t rawIndex = geometry.indices[object.drawRange.first + index];
			const std::int64_t vertexIndex = static_cast<std::int64_t>(rawIndex) + object.drawRange.baseVertex;

			if (vertexIndex < 0 || static_cast<std::uint64_t>(vertexIndex) >= geometry.vertexCount) 
			{
				return Fail("Index plus base vertex is outside the Geometry.");
			}
		}
	}

	return {};
}

Result ResolveDrawParameters(
	const MaterialDesc& material,
	const RenderObject& object,
	MaterialHandle selectedMaterial,
	std::vector<MaterialParameter>& parameters)
{
	std::vector<MaterialParameter> resolved;

	if (selectedMaterial == object.materialBinding.handle)
	{
		const auto& overrides = object.materialBinding.overrides;
		Result checked = ValidateMaterialParameters(overrides);

		if (!checked.IsSuccess())
		{
			return Fail("ResolveDrawParameters: " + checked.message);
		}

		resolved = overrides;
	}

	// Resolve the material parameters.
	for (const auto& parameter : material.parameters)
	{
		if (!FindParameter(resolved, parameter.name))
		{
			resolved.push_back(parameter);
		}
	}

	// Resolve the vertex factory parameters.
	const auto& factoryOverrides = object.vertexFactoryBinding.overrides;
	const Result checked = ValidateMaterialParameters(factoryOverrides);

	if (!checked.IsSuccess())
	{
		return Fail("ResolveDrawParameters: Vertex Factory overrides:" + checked.message);
	}

	for (const auto& parameter : factoryOverrides)
	{
		if (FindParameter(resolved, parameter.name))
		{
			return Fail("ResolveDrawParameters: Material and Vertex Factory both supply parameter " + parameter.name);
		}

		resolved.push_back(parameter);
	}

	parameters = std::move(resolved);
	return {};
}

template<class Handle>
std::string FormatDefinitionHandle(Handle handle)
{
	return std::to_string(
		handle.ownerId) + "/" +
		std::to_string(handle.slotIndex) + "/" +
		std::to_string(handle.generation);
}

std::string DescribeVariantKey(const ShaderVariantKey& key)
{
	return
		"Material Shader " + FormatDefinitionHandle(key.material) +
		", Vertex Factory " + FormatDefinitionHandle(key.vertexFactory) +
		", Pass Shader " + FormatDefinitionHandle(key.pass);
}

PipelineDesc MakeVariantPipelineDesc(
	const ShaderVariantRequest& request,
	const ShaderVariant& shaders,
	const VertexFactoryDesc& factory)
{
	PipelineDesc desc;
	desc.vertexShader = shaders.vertex;
	desc.pixelShader = shaders.pixel;
	desc.blend = request.settings.blend;
	desc.depth = request.settings.depth;
	desc.cull = request.settings.cull;
	desc.fill = request.settings.fill;
	desc.inputLayout = factory.inputLayout;

	return desc;
}

bool HasSource(const ShaderSource& source)
{
	return !source.logicalPath.empty() && !source.text.empty();
}

} // namespace

Result ValidateFrameInputs(const FrameRenderData& data)
{
	if (!std::isfinite(data.time))
	{
		return Fail("ValidateFrameInputs : Time must be a finite value.");
	}

	// Validate the value of optional directional light.
	if (data.lights.directionalLight.has_value())
	{
		const Result checked = ValidateLight(*data.lights.directionalLight);

		if (!checked.IsSuccess())
		{
			return {false, "ValidateFrameInputs : invalid Frame light input"};
		}
	}

	for (const SpotLight& light : data.lights.spotLights)
	{
		const Result checked = ValidateLight(light);
		if (!checked.IsSuccess())
		{
			return checked;
		}
	}

	// Validate each view's parameters.
	for (const auto& view : data.views)
	{
		if (!std::isfinite(view.exposure) || view.exposure < 0)
		{
			return Fail("ValidateFrameInputs : Exposure must be a finite nonnegative multiplier.");
		}

		if (!Finite(view.view) || !Finite(view.projection) ||
			!Finite(Vector4{view.cameraPosition.x, view.cameraPosition.y, view.cameraPosition.z, 0}))
		{
			return {false, "ValidateFrameInputs : invalid Frame view input"};
		}
	}

	return {};
}

Result DrawResources::ValidateMaterialPipelines(const MaterialDesc& desc)
{
	if (!m_pipelineResources.FindForNewUse(desc.pipeline))
	{
		return Fail("ValidateMaterialPipelines :Material Pipeline handle is invalid.");
	}

	// Check for the optional shadow pipleine.
	// This pipleine is used when the material is drawn in the built-in Shadow pass.
	if (desc.shadowPipeline)
	{
		const auto* shadow = m_pipelineResources.FindForNewUse(*desc.shadowPipeline);

		if (!shadow)
		{
			return Fail("ValidateMaterialPipelines :Material Shadow Pipeline handle is invalid.");
		}

		const PipelineDesc& shadowDesc = shadow->desc;

		// Shadow pipeline must be opaque, depth-read/write.
		if (shadowDesc.pixelShader != ShaderHandle{} ||
			shadowDesc.blend != BlendMode::Opaque ||
			shadowDesc.depth != DepthMode::ReadWrite)
		{
			return Fail("ValidateMaterialPipelines :Material Shadow Pipeline must be opaque, depth-write, and pixel shader-less.");
		}
	}

	return {};
}

ResourceRegistrationResult<GeometryHandle> DrawResources::Register(const GeometryDesc& desc)
{
	return m_geometryResources.Register(desc);
}

ResourceRegistrationResult<TextureHandle> DrawResources::Register(const TextureDesc& desc)
{
	return m_textureResources.Register(desc);
}

ResourceRegistrationResult<ShaderHandle> DrawResources::Register(const ShaderDesc& desc)
{
	auto candidate = std::make_unique<ShaderContent>();

	auto result = ReflectShader(desc, *candidate);

	if (!result.IsSuccess())
	{
		return {result, {}};
	}

	return m_shaderResources.Register(std::move(candidate));
}

ResourceRegistrationResult<PipelineHandle> DrawResources::Register(const PipelineDesc& desc)
{
	auto checked = ValidatePipelineDesc(desc);

	if (!checked.IsSuccess())
	{
		return {checked, {}};
	}

	// Find shader resources.
	auto* vs = m_shaderResources.FindForNewUse(desc.vertexShader);
	auto* ps = m_shaderResources.FindForNewUse(desc.pixelShader);

	if (!vs || vs->metadata.stage != ShaderStage::Vertex)
	{
		return {{false, "RegisterPipeline: Vertex shader handle is invalid or not a vertex shader."}, {}};
	}

	if (desc.pixelShader != ShaderHandle{} && (!ps || ps->metadata.stage != ShaderStage::Pixel))
	{
		return {{false, "RegisterPipeline: Pixel shader handle is invalid or not a pixel shader."}, {}};
	}

	// Check the correspondence between output from VS and input to PS. 
	checked = ValidateShaderLink(*vs, ps);

	if (!checked.IsSuccess())
	{
		return {checked, {}};
	}

	auto candidate = std::make_unique<PipelineContent>();

	candidate->desc = desc;

	// Merge bindings shared between VS and PS.
	checked = MergeMetadata(vs->metadata, ps ? &ps->metadata : nullptr, candidate->layout);

	if (!checked.IsSuccess())
	{
		return {checked, {}};
	}

	// Apply the standard MeshVertex layout if the Pipeline input layout is empty.
	if (candidate->desc.inputLayout.empty())
	{
		candidate->desc.inputLayout = StandardMeshVertexLayout();
	}

	checked = backend::ValidateVertexInputLayout(candidate->desc.inputLayout, vs->metadata.vertexInputs);

	if (!checked.IsSuccess())
	{
		return {checked, {}};
	}

	const auto tables = std::count_if(
		candidate->layout.resources.begin(), candidate->layout.resources.end(),
		[](const auto& binding)
		{
			return binding.kind != ShaderResourceKind::Sampler;
		});

	if (candidate->layout.constants.size() * 2 + tables > 64)
	{
		return {{false, "RegisterPipeline: Root Signature exceeds 64 DWORDs"}, {}};
	}

	return m_pipelineResources.Register(std::move(candidate));
}

ResourceRegistrationResult<MaterialHandle> DrawResources::Register(const MaterialDesc& desc)
{
	// Validate the material description.
	Result checked = ValidateMaterial(desc);

	if (!checked.IsSuccess())
	{
		return {checked, {}};
	}

	// Validate that the material's pipeline
	// and optional shadow pipeline are valid.
	checked = ValidateMaterialPipelines(desc);

	if (!checked.IsSuccess())
	{
		return { checked,{} };
	}

	auto candidate = std::make_unique<MaterialContent>();
	candidate->desc = desc;

	return m_materialResources.Register(std::move(candidate));
}

ResourceRegistrationResult<MaterialHandle> DrawResources::Register(const ShaderMaterialDesc& desc)
{
	auto content = std::make_unique<MaterialContent>();
	Result initialized = InitializeShaderMaterial(desc, *content);

	if (!initialized.IsSuccess())
	{
		return { initialized,{} };
	}

	return m_materialResources.Register(std::move(content));
}

ResourceRegistrationResult<MaterialShaderHandle> DrawResources::Register(const MaterialShaderDesc& desc)
{
	if (!HasSource(desc.source))
	{
		return { Fail("RegisterMaterialShader: Missing source code."),{} };
	}

	auto definition = std::make_unique<Definition<MaterialShaderDesc>>();
	definition->desc = desc;

	return m_materialShaderDefinitions.Register(std::move(definition));
}

ResourceRegistrationResult<VertexFactoryHandle> DrawResources::Register(const VertexFactoryDesc& desc)
{
	if (!HasSource(desc.source))
	{
		return { Fail("RegisterVertexFactory: Missing source code."),{} };
	}

	const Result layout = backend::ValidateVertexInputLayout(desc.inputLayout, {});

	if (!layout.IsSuccess())
	{
		return { layout,{} };
	}

	auto definition = std::make_unique<Definition<VertexFactoryDesc>>();
	definition->desc = desc;

	return m_vertexFactoryDefinitions.Register(std::move(definition));
}

ResourceRegistrationResult<PassShaderHandle> DrawResources::Register(const PassShaderDesc& desc)
{
	if (!HasSource(desc.vertex.source) || desc.vertex.entryPoint.empty())
	{
		return { Fail("RegisterPassShader: Missing vertex source or entry point."),{} };
	}

	if (desc.pixel && (!HasSource(desc.pixel->source) || desc.pixel->entryPoint.empty()))
	{
		return { Fail("RegisterPassShader: Missing pixel source or entry point."),{} };
	}

	auto definition = std::make_unique<Definition<PassShaderDesc>>();
	definition->desc = desc;

	return m_passShaderDefinitions.Register(std::move(definition));
}

Result DrawResources::UpdateMaterial(MaterialHandle handle, const MaterialDesc& desc)
{
	Result checked = ValidateMaterial(desc);

	if (!checked.IsSuccess())
	{
		return checked;
	}

	checked = ValidateMaterialPipelines(desc);

	if (!checked.IsSuccess())
	{
		return checked;
	}

	auto candidate = std::make_unique<MaterialContent>();
	candidate->desc = desc;

	return m_materialResources.Update(handle, std::move(candidate));
}

Result DrawResources::UpdateMaterial(MaterialHandle handle, const ShaderMaterialDesc& desc)
{
	auto content = std::make_unique<MaterialContent>();
	Result initialized = InitializeShaderMaterial(desc, *content);

	if (!initialized.IsSuccess())
	{
		return initialized;
	}

	return m_materialResources.Update(handle, std::move(content));
}

Result DrawResources::Destroy(ShaderHandle handle)
{
	for (const auto& entry : m_shaderVariants)
	{
		if (entry.second.vertex == handle ||
			(entry.second.pixel != ShaderHandle{} && entry.second.pixel == handle))
		{
			return Fail("Destroy Shader: A published Variant Shader is retained until Renderer Finalize.");
		}
	}

	return m_shaderResources.Destroy(handle);
}

Result DrawResources::Destroy(PipelineHandle handle)
{
	for (const auto& entry : m_sharedPipelines)
	{
		if (entry.second == handle)
		{
			return Fail("Destroy Pipeline: A shared Pipeline is retained until Renderer Finalize.");
		}
	}

	return m_pipelineResources.Destroy(handle);
}

Result DrawResources::ResolveTextureInput(
	TextureHandle selectedHandle,
	const ShaderResourceBinding& requirement,
	TextureHandle& handle, TextureContent*& content)
{
	// Invalid identity remains invalid. Only this draw's sampling source changes;
	// the caller's Material and registration table retain their original values.
	handle = selectedHandle;

	if (!m_textureResources.FindForNewUse(selectedHandle))
	{
		handle = fallbackTexture;
	}

	content = m_textureResources.FindRegisteredContent(handle);

	if (!content || !m_textureResources.FindForNewUse(handle))
	{
		return Fail("Texture and resident substitute unavailable: " + requirement.name);
	}

	return {};
}

Result DrawResources::ResolveStructuredBuffer(
	std::span<const MaterialParameter> parameters,
	const ShaderResourceBinding& requirement,
	const backend::StructuredBufferGpuData*& outGpuData)
{
	const auto* parameter = FindParameter(parameters, requirement.name);

	if (!parameter)
	{
		return Fail("Missing StructuredBuffer parameter: " + requirement.name);
	}

	const auto* handle = std::get_if<BufferHandle>(&parameter->value);

	if (!handle)
	{
		return Fail("StructuredBuffer parameter type mismatch: " + requirement.name);
	}

	Result resolved = m_bufferResources.Resolve(
		*handle,
		requirement.elementStride,
		outGpuData
	);

	if (!resolved.IsSuccess())
	{
		resolved.message = requirement.name + ": " + resolved.message;
	}

	return resolved;
}

Result DrawResources::ValidateStructuredBuffers(
	std::span<const MaterialParameter> parameters,
	const ShaderMetadata& layout)
{
	for (const auto& resource : layout.resources)
	{
		if (resource.kind != ShaderResourceKind::StructuredBuffer || resource.registerSpace == kRendererRegisterSpace)
		{
			continue;
		}

		const backend::StructuredBufferGpuData* gpuData = nullptr;

		Result resolved = ResolveStructuredBuffer(parameters, resource, gpuData);

		if (!resolved.IsSuccess())
		{
			return resolved;
		}
	}

	return {};
}

// Use the Material value's handle type to select the correct Registry owner.
// This operation creates no read-only alias handle, descriptor ownership or duplicated GPU image.
Result DrawResources::ResolveSampledTexture(
	std::span<const MaterialParameter> parameters,
	const ShaderResourceBinding& requirement,
	SampledTexture& sampled)
{
	const MaterialParameter* parameter = FindParameter(parameters, requirement.name);

	if (!parameter)
	{
		return Fail("Missing Texture2D parameter: " + requirement.name);
	}

	if (const auto* handle = std::get_if<RenderTargetTextureHandle>(&parameter->value))
	{
		RenderTargetInput target;
		target.handle = *handle;
		target.content = m_renderTargetResources.FindForNewUse(*handle);

		if (target.content && target.content->gpuData)
		{
			sampled = target;
			return {};
		}

		UploadedTextureInput fallback;
		fallback.handle = fallbackTexture;
		fallback.content = m_textureResources.FindRegisteredContent(fallbackTexture);

		if (!fallback.content || !m_textureResources.FindForNewUse(fallbackTexture))
		{
			return Fail("RenderTargetTexture and resident substitute unavailable: " + requirement.name);
		}

		sampled = fallback;
		return {};
	}

	const auto* handle = std::get_if<TextureHandle>(&parameter->value);

	if (!handle)
	{
		return Fail("Texture2D Material type mismatch: " + requirement.name);
	}

	UploadedTextureInput texture;
	Result resolved = ResolveTextureInput(*handle, requirement, texture.handle, texture.content);
	
	if (resolved.IsSuccess())
	{
		sampled = texture;
	}

	return resolved;
}

// Resolve the final Pipeline after applying View overrides, then validate its complete input contract.
// Vertex deformation and Texture Alpha inputs must remain available in a compatible override.
// This strict leaf resolver never changes caller identities. FrameDrawContext
// may retry with a scoped substitute after retaining the original failure cause.
Result DrawResources::ResolveDrawInputs(
	const RenderObject& object,
	std::size_t objectIndex,
	const DrawSettings& settings,
	DrawInputs& inputs,
	DrawDiagnostic& diagnostic,
	PipelineHandle defaultShadow)
{
	diagnostic.objectIndex = objectIndex;
	diagnostic.geometry = object.geometry;
	diagnostic.material = settings.materialOverride.value_or(object.materialBinding.handle);

	DrawInputs selected;
	selected.depthOverride = settings.depthOverride;

	if (selected.depthOverride)
	{
		const DepthMode mode = *selected.depthOverride;
		const bool supported =
			mode == DepthMode::Disabled || mode == DepthMode::ReadOnly || mode == DepthMode::ReadWrite;

		if (!supported)
		{
			return Fail("Unsupported draw Depth override.");
		}
	}

	if (!object.procedural)
	{
		if (!m_geometryResources.FindForNewUse(object.geometry))
		{
			return Fail("Geometry unavailable: " + m_geometryResources.DescribeUnavailable(object.geometry));
		}

		selected.geometry = m_geometryResources.FindRegisteredContent(object.geometry);
		diagnostic.geometryRevision = selected.geometry->revision;
	}

	const auto* material = m_materialResources.FindForNewUse(diagnostic.material);

	if (!material)
	{
		return {false, "Material unavailable: " + m_materialResources.DescribeUnavailable(diagnostic.material)};
	}

	diagnostic.materialRevision = material->revision;

	if (settings.pipelineOverride)
	{
		diagnostic.pipeline = *settings.pipelineOverride;
	}
	else if (material->shader != MaterialShaderHandle{})
	{
		std::optional<ShaderVariantRequest> request;
		Result requested = GetVariantRequest(*material, object, settings, request);

		if (!requested.IsSuccess())
		{
			diagnostic.stage = "VariantResolve";
			return requested;
		}

		const auto shaders = FindShaderVariant(request->key);

		if (!shaders)
		{
			diagnostic.stage = "VariantResolve";
			return Fail(DescribeVariantFailure(*request, "Shader Variant is not registered."));
		}

		const auto* factory = m_vertexFactoryDefinitions.FindForNewUse(request->key.vertexFactory);
		const PipelineDesc description = MakeVariantPipelineDesc(*request, *shaders, factory->desc);
		diagnostic.pipeline = FindVariantPipeline(description);

		if (diagnostic.pipeline == PipelineHandle{})
		{
			diagnostic.stage = "VariantResolve";
			return Fail(DescribeVariantFailure(*request, "Pipeline for the Variant and render settings is not registered."));
		}

		// The depth override is already represented by this logical Pipeline.
		selected.depthOverride.reset();
	}
	else if (defaultShadow != PipelineHandle{})
	{
		diagnostic.pipeline = material->desc.shadowPipeline.value_or(defaultShadow);

		if (material->desc.shadowPipeline)
		{
			selected.depthOverride.reset();
		}
	}
	else
	{
		diagnostic.pipeline = material->desc.pipeline;
	}

	selected.pipeline = m_pipelineResources.FindForNewUse(diagnostic.pipeline);

	if (!selected.pipeline)
	{
		return {false, "Pipeline unavailable: " + m_pipelineResources.DescribeUnavailable(diagnostic.pipeline)};
	}

	const DepthMode effectiveDepth = selected.depthOverride.value_or(selected.pipeline->desc.depth);

	if (selected.pipeline->desc.blend == BlendMode::Alpha && effectiveDepth == DepthMode::ReadWrite)
	{
		return Fail("Alpha draws cannot write Depth, including View overrides.");
	}

	diagnostic.vertexShader = selected.pipeline->desc.vertexShader;
	diagnostic.pixelShader = selected.pipeline->desc.pixelShader;
	selected.vertexShader = m_shaderResources.FindForNewUse(diagnostic.vertexShader);
	selected.pixelShader = m_shaderResources.FindForNewUse(diagnostic.pixelShader);
	const bool requiredPixelMissing = diagnostic.pixelShader != ShaderHandle{} && !selected.pixelShader;

	if (!selected.vertexShader || requiredPixelMissing)
	{
		return {false,
			"Dependent Shader unavailable: VS " +
			m_shaderResources.DescribeUnavailable(diagnostic.vertexShader) +
			"; PS " +
			m_shaderResources.DescribeUnavailable(diagnostic.pixelShader)};
	}

	diagnostic.vertexRevision = selected.vertexShader->revision;
	diagnostic.pixelRevision = selected.pixelShader ? selected.pixelShader->revision : 0;

	if (!Finite(object.world) || !Finite(object.tint))
	{
		return {false, "World and Tint must be finite."};
	}

	const float worldDeterminant = object.world.Determinant();

	if (!std::isfinite(worldDeterminant) || std::abs(worldDeterminant) < 1e-12f)
	{
		return {false, "World must be invertible."};
	}

	const bool supportedBillboard = object.billboard == BillboardMode::None ||
									object.billboard == BillboardMode::Spherical ||
									object.billboard == BillboardMode::Cylindrical;

	if (!supportedBillboard)
	{
		return Fail("Unsupported Billboard mode.");
	}

	if (object.scissor)
	{
		if (object.scissor->right < object.scissor->left || object.scissor->bottom < object.scissor->top)
		{
			return Fail("Scissor coordinates are reversed.");
		}
	}

	Result geometryChecked = ValidateGeometrySelection(object, selected);

	if (!geometryChecked.IsSuccess())
	{
		return geometryChecked;
	}

	Result parameterResolved =
		ResolveDrawParameters(
			material->desc,
			object,
			diagnostic.
			material,
			selected.parameters);

	if (!parameterResolved.IsSuccess())
	{
		return parameterResolved;
	}

	const auto& passOverrides = settings.passParameters.overrides;
	Result passParameterChecked = ValidatePassDrawParameters(passOverrides);

	if (!passParameterChecked.IsSuccess())
	{
		return Fail("Pass parameter overrides: " + passParameterChecked.message);
	}

	selected.passParameters = passOverrides;

	// Validate logical inputs without retaining packed GPU bytes for every Object.
	for (const auto& buffer : selected.pipeline->layout.constants)
	{
		if (buffer.registerSpace == kRendererRegisterSpace)
		{
			continue;
		}

		const auto& parameters =
			buffer.binding == kMaterialConstantRegister ?
			selected.parameters : selected.passParameters;

		for (const auto& variable : buffer.variables)
		{
			if (!variable.used)
			{
				continue;
			}

			const MaterialParameter* parameter = FindParameter(parameters, variable.name);

			if (!parameter)
			{
				return { false, "Missing draw parameter: " + variable.name };
			}

			if (TypeOf(parameter->value) != variable.type)
			{
				return { false, "Draw parameter type mismatch: " + variable.name };
			}
		}
	}

	for (const auto& requirement : selected.pipeline->layout.resources)
	{
		// Reserved View-common data is supplied by FrameDrawContext, never a
		// Material parameter. Reflection already verified its exclusive slot.
		if (requirement.name == "RendererShadowMap")
		{
			continue;
		}

		if (requirement.kind != ShaderResourceKind::Texture2D)
		{
			continue;
		}

		SampledTexture sampled;
		Result resolved = ResolveSampledTexture(selected.parameters, requirement, sampled);

		if (!resolved.IsSuccess())
		{
			return resolved;
		}
	}

	inputs = std::move(selected);
	return {};
}

Result DrawResources::InitializeShaderMaterial(
	const ShaderMaterialDesc& desc,
	MaterialContent& content)
{
	if (!m_materialShaderDefinitions.FindForNewUse(desc.shader))
	{
		return Fail("Material Shader definition is unavailable.");
	}

	Result checked = ValidateMaterialParameters(desc.parameters);

	if (!checked.IsSuccess())
	{
		return checked;
	}

	content.shader = desc.shader;
	content.renderSettings = desc.renderSettings;
	content.desc.parameters = desc.parameters;

	return {};
}

Result DrawResources::GetVariantSources(
	const ShaderVariantKey& key,
	ShaderVariantSources& sources)
{
	const auto* material = m_materialShaderDefinitions.FindForNewUse(key.material);
	auto* factory = m_vertexFactoryDefinitions.FindForNewUse(key.vertexFactory);
	auto* pass = m_passShaderDefinitions.FindForNewUse(key.pass);

	if (!material || !factory || !pass)
	{
		return Fail("GetVariantSources: Missing Material/VertexFactory/Pass definition.");
	}

	sources.material = material->desc;
	sources.vertexFactory = factory->desc;
	sources.pass = pass->desc;

	return {};
}

std::optional<ShaderVariant> DrawResources::FindShaderVariant(const ShaderVariantKey& key) const
{
	for (const auto& [registeredKey, shaders] : m_shaderVariants)
	{
		if (registeredKey == key)
		{
			return shaders;
		}
	}

	return std::nullopt;
}

PipelineHandle DrawResources::FindVariantPipeline(const PipelineDesc& desc) const
{
	for (const auto& [registeredDesc, handle] : m_sharedPipelines)
	{
		if (registeredDesc == desc)
		{
			return handle;
		}
	}

	return {};
}

Result DrawResources::GetVariantRequest(
	const MaterialContent& material,
	const RenderObject& object,
	const DrawSettings& settings,
	std::optional<ShaderVariantRequest>& request)
{
	request.reset();

	if (settings.pipelineOverride || material.shader == MaterialShaderHandle{})
	{
		return {};
	}

	ShaderVariantRequest candidate;
	candidate.key.material = material.shader;
	candidate.key.vertexFactory = object.vertexFactoryBinding.handle;
	candidate.key.pass = settings.passShader;

	const auto* pass = m_passShaderDefinitions.FindForNewUse(candidate.key.pass);

	if (!pass || !m_vertexFactoryDefinitions.FindForNewUse(candidate.key.vertexFactory))
	{
		return Fail(
			"GetVariantRequest: Draw requires a registered Pass Shader and Vertex Factory. " +
			DescribeVariantKey(candidate.key));
	}

	candidate.settings = material.renderSettings;

	const PassShaderDesc& passDesc = pass->desc;
	candidate.settings.blend = passDesc.blend.value_or(candidate.settings.blend);
	candidate.settings.depth = passDesc.depth.value_or(candidate.settings.depth);
	candidate.settings.cull = passDesc.cull.value_or(candidate.settings.cull);
	candidate.settings.fill = passDesc.fill.value_or(candidate.settings.fill);

	if (settings.depthOverride)
	{
		candidate.settings.depth = *settings.depthOverride;
	}

	request = std::move(candidate);
	return {};
}

void DrawResources::CollectVariantRequest(
	const RenderObject& object,
	const DrawSettings& settings,
	std::vector<ShaderVariantRequest>& requests)
{
	const auto matrialHandle = settings.materialOverride.value_or(object.materialBinding.handle);
	const auto* material = m_materialResources.FindForNewUse(matrialHandle);

	if (!material)
	{
		return;
	}

	std::optional<ShaderVariantRequest> request;
	const Result resolved = GetVariantRequest(*material, object, settings, request);

	if (!resolved.IsSuccess() || !request)
	{
		// Draw resolution reports this failure with the actual View and Object index.
		return;
	}

	// Store the new request only if it is not already present in the list.
	if (std::find(requests.begin(), requests.end(), *request) == requests.end())
	{
		requests.push_back(*request);
	}
}

void DrawResources::PrepareVariants(std::span<const ShaderVariantRequest> requests)
{
	m_variantPreparationErrors.clear();

	for (const ShaderVariantRequest& request : requests)
	{
		Result prepared = PrepareVariant(request);

		if (!prepared.IsSuccess())
		{
			// Store the request and its failure message for later reporting.
			m_variantPreparationErrors.emplace_back(request, std::move(prepared.message));
		}
	}
}

std::string DrawResources::DescribeVariantFailure(
	const ShaderVariantRequest& request,
	const char* defaultMessage) const
{
	for (const auto& [failedRequest, message] : m_variantPreparationErrors)
	{
		if (request == failedRequest)
		{
			return message + " " + DescribeVariantKey(request.key);
		}
	}

	return std::string(defaultMessage) + " " + DescribeVariantKey(request.key);
}

Result DrawResources::PrepareVariant(const ShaderVariantRequest& request)
{
	const auto existing = FindShaderVariant(request.key);

	if (existing)
	{
		return RegisterVariantPipeline(request, *existing).result;
	}

	if (!m_variantBytecodeProvider)
	{
		return Fail("PrepareVariant: No bytecode provider was configured for the Shader Variant.");
	}

	// Collect the sources for the Material, Vertex Factory, and Pass Shader from registries.
	ShaderVariantSources sources;
	Result found = GetVariantSources(request.key, sources);

	if (!found.IsSuccess())
	{
		return found;
	}

	ShaderVariantBytecode bytecode;

	try
	{
		// Call the configured bytecode provider to generate the shader variant bytecode.
		bytecode = m_variantBytecodeProvider(sources);
	}
	catch (const std::exception& error)
	{
		return Fail("PrepareVariant: Shader Variant bytecode provider threw: " + std::string(error.what()));
	}
	catch (...)
	{
		return Fail("PrepareVariant: Shader Variant bytecode provider threw an unknown exception.");
	}

	if (!bytecode.result.IsSuccess())
	{
		return Fail("PrepareVariant: Shader Variant bytecode provider failed: " + bytecode.result.message);
	}

	if (bytecode.vertex.empty() || sources.pass.pixel.has_value() != !bytecode.pixel.empty())
	{
		return Fail("PrepareVariant: Shader Variant bytecode provider returned incomplete bytecode.");
	}

	ShaderVariant staged;

	// Lambda function to discard any staged shaders in case of failure.
	const auto discardStaged = [&]()
		{
			for (ShaderHandle handle : {staged.vertex, staged.pixel})
			{
				// If the destruction of a staged shader fails, log an error and terminate the program.
				if (handle != ShaderHandle{} && !m_shaderResources.Destroy(handle).IsSuccess())
				{
					std::terminate();
				}

				staged = {};
			}
		};

	// Create a new shader variant by registering the vertex and pixel shaders,
	// and then registering the corresponding pipeline.
	try
	{
		ShaderDesc vertex;
		vertex.stage = ShaderStage::Vertex;
		vertex.bytecode = bytecode.vertex;
		auto registeredVertex = Register(vertex);

		if (!registeredVertex.result.IsSuccess())
		{
			return std::move(registeredVertex.result);
		}

		staged.vertex = registeredVertex.handle;

		if (sources.pass.pixel)
		{
			ShaderDesc pixel;
			pixel.stage = ShaderStage::Pixel;
			pixel.bytecode = bytecode.pixel;
			auto registeredPixel = Register(pixel);

			if (!registeredPixel.result.IsSuccess())
			{
				discardStaged();
				return std::move(registeredPixel.result);
			}

			staged.pixel = registeredPixel.handle;
		}

		auto pipeline = RegisterVariantPipeline(request, staged);

		if (!pipeline.result.IsSuccess())
		{
			discardStaged();
		}

		return std::move(pipeline.result);
	}
	catch (...)
	{
		discardStaged();
		throw;
	}
}

ResourceRegistrationResult<PipelineHandle> DrawResources::RegisterVariantPipeline(
	const ShaderVariantRequest& request,
	const ShaderVariant& shaders)
{
	const auto* factory = m_vertexFactoryDefinitions.FindForNewUse(request.key.vertexFactory);

	if (!m_materialShaderDefinitions.FindForNewUse(request.key.material) || !factory) 
	{
		return { Fail(
			"RegisterVariantPipeline: Shader Variant definition is unavailable. " +
			DescribeVariantKey(request.key)),{} };
	}

	const auto* pass = m_passShaderDefinitions.FindForNewUse(request.key.pass);
	const bool hasPixel = shaders.pixel != ShaderHandle{};

	if (!pass || pass->desc.pixel.has_value() != hasPixel)
	{
		return { Fail(
			"RegisterVariantPipeline: Shader Variant Pass definition is unavailable or mismatched. " +
			DescribeVariantKey(request.key)),{} };
	}

	const auto registered = FindShaderVariant(request.key);

	if (registered && *registered != shaders)
	{
		return { Fail(
			"RegisterVariantPipeline: Shader Variant already registered with different shaders. " +
			DescribeVariantKey(request.key)),{} };
	}

	const PipelineDesc desc = MakeVariantPipelineDesc(request, shaders, factory->desc);
	PipelineHandle pipeline = FindVariantPipeline(desc);

	if (!registered)
	{
		m_shaderVariants.reserve(m_shaderVariants.size() + 1);
	}

	// Register the pipeline if it does not already exist.
	if (pipeline == PipelineHandle{})
	{
		m_sharedPipelines.reserve(m_sharedPipelines.size() + 1);
		const auto created = Register(desc);

		if (!created.result.IsSuccess())
		{
			return created;
		}

		pipeline = created.handle;
		m_sharedPipelines.emplace_back(desc, pipeline);
	}

	if (!registered)
	{
		m_shaderVariants.emplace_back(request.key, shaders);
	}

	return { {}, pipeline };
}

Result DrawResources::GetOrCreatePipelineVariant(
	const DrawInputs& inputs, const DrawDiagnostic& diagnostic,
	const graph::OutputLayout& output, backend::Backend& backend,
	PipelineVariant*& result)
{
	auto& pipeline = *inputs.pipeline;
	const DepthMode effectiveDepth = inputs.depthOverride.value_or(pipeline.desc.depth);

	if (output.colorFormats.size() > 1 || output.sampleCount != 1 || output.sampleQuality)
	{
		return {false, "GetOrCreatePipelineVariant: Multi-sample and multi-render target pipelines are not supported."};
	}

	if (effectiveDepth != DepthMode::Disabled && !output.depthFormat)
	{
		return {
			false,
			"GetOrCreatePipelineVariant: Depth mode is enabled but no depth format is provided in the output layout."};
	}

	const bool colorCountMismatch =
		inputs.pixelShader && inputs.pixelShader->metadata.colorOutputs != output.colorFormats.size();
	const bool missingPixelShader = !inputs.pixelShader && !output.colorFormats.empty();

	if (colorCountMismatch || missingPixelShader)
	{
		return {false, "GetOrCreatePipelineVariant: Pixel shader color output count does not match the output layout."};
	}

	Pipelinekey key;
	key.pipeline = diagnostic.pipeline;
	key.vertex = pipeline.desc.vertexShader;
	key.pixel = pipeline.desc.pixelShader;
	key.vertexRevision = inputs.vertexShader->revision;
	key.pixelRevision = inputs.pixelShader ? inputs.pixelShader->revision : 0;

	key.vertexLayout = 1;

	key.colors = output.colorFormats;
	key.depth = output.depthFormat;
	key.sampleCount = output.sampleCount;
	key.effectiveDepth = effectiveDepth;
	key.sampleQuality = output.sampleQuality;

	for (auto& variant : pipeline.variants)
	{
		if (variant.key == key)
		{
			result = &variant;
			return {};
		}
	}

	PipelineVariant candidate;
	candidate.key = key;

	backend::PipelineBuildInputs build;
	build.description = &pipeline.desc;
	build.layout = &pipeline.layout;
	build.vertex = inputs.vertexShader;
	build.pixel = inputs.pixelShader;
	build.output = &output;
	build.depth = effectiveDepth;
	Result created = backend::BuildPipeline(backend.GetNativeDevice(), build, candidate.gpu);

	if (!created.IsSuccess())
	{
		return created;
	}

	pipeline.variants.push_back(std::move(candidate));
	result = &pipeline.variants.back();

	return {};
}

} // namespace rendering::detail
