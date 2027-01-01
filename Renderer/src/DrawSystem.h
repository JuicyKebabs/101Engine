#pragma once

#include "Resource/ShaderData.h"
#include "DrawCommand.h"
#include "DrawPlan.h"
#include "Graph/OutputLayout.h"
#include "Resource/GeometryRegistry.h"
#include "Resource/TextureRegistry.h"
#include "Resource/RenderTargetTextureRegistry.h"
#include "Resource/TextureReadbackRegistry.h"
#include "Resource/VersionedRegistry.h"
#include "Resource/BufferRegistry.h"
#include "Backend/Backend.h"
#include "Backend/PipelineGpu.h"
#include "Renderer/FrameRenderData.h"
#include "Renderer/ShaderVariants.h"

#include <array>

//----------------------------------------------------------------------------
// DrawResources
// Resource registration, input validation and Pipeline variant caching.
// Command preparation lives in DrawCommandPreparation.cpp;
// native PSO creation belongs to Backend.
//----------------------------------------------------------------------------

namespace rendering::detail
{

class FrameDrawContext;

struct ShaderVariantKey
{
	MaterialShaderHandle material;
	VertexFactoryHandle vertexFactory;
	PassShaderHandle pass;

	bool operator==(const ShaderVariantKey& other) const noexcept = default;
};

struct ShaderVariantRequest
{
	ShaderVariantKey key;
	MaterialRenderSettings settings;

	bool operator==(const ShaderVariantRequest& other) const
	{
		return
			key == other.key &&
			settings.blend == other.settings.blend &&
			settings.depth == other.settings.depth &&
			settings.cull == other.settings.cull &&
			settings.fill == other.settings.fill;
	}
};

struct ShaderVariant
{
	ShaderHandle vertex;
	ShaderHandle pixel;

	bool operator==(const ShaderVariant& other) const noexcept = default;
};

struct Pipelinekey
{
	PipelineHandle pipeline;
	ShaderHandle vertex;
	ShaderHandle pixel;
	std::uint64_t vertexRevision = 0;
	std::uint64_t pixelRevision = 0;
	std::uint32_t vertexLayout = 0;
	std::uint32_t pixelLayout = 0;
	std::vector<graph::GraphTextureFormat> colors;
	std::optional<graph::GraphTextureFormat> depth;
	std::uint32_t sampleCount = 1;
	DepthMode effectiveDepth = DepthMode::Disabled;
	std::uint32_t sampleQuality = 0;
	bool operator==(const Pipelinekey& other) const noexcept = default;
};

struct PipelineVariant
{
	Pipelinekey key;
	backend::PipelineGpuData gpu;
};

struct PipelineContent
{
	std::uint64_t revision = 1;
	PipelineDesc desc;
	ShaderMetadata layout;
	std::vector<PipelineVariant> variants;
};

struct MaterialContent
{
	std::uint64_t revision = 1;
	MaterialDesc desc;
	MaterialShaderHandle shader;
	MaterialRenderSettings renderSettings;
};

// One lookup's borrowed results. Never stored as a second array of RenderObjects.
struct DrawInputs
{
	// Temporary resolution metadata. It never rewrites the submitted Object.
	bool geometrySubstituted = false;
	std::optional<DepthMode> depthOverride;
	GeometryContent* geometry = nullptr;
	std::vector<MaterialParameter> parameters;
	std::vector<MaterialParameter> passParameters;
	PipelineContent* pipeline = nullptr;
	ShaderContent* vertexShader = nullptr;
	ShaderContent* pixelShader = nullptr;
};

// A successful resolution selects one typed owner. All pointers are Render-scope borrows.
struct UploadedTextureInput
{
	TextureHandle handle;
	TextureContent* content = nullptr;
};

struct RenderTargetInput
{
	RenderTargetTextureHandle handle;
	RenderTargetTextureContent* content = nullptr;
};

using SampledTexture = std::variant<std::monostate, UploadedTextureInput, RenderTargetInput, backend::DepthTexture*>;

using RenderList = std::vector<std::size_t>;

class DrawResources
{
public:
	explicit DrawResources(
		std::uint32_t owner,
		ShaderVariantBytecodeProvider bytecodeProvider)
		:
		m_geometryResources(owner),
		m_textureResources(owner),
		m_renderTargetResources(owner),
		m_readbackResources(owner),
		m_shaderResources(owner),
		m_pipelineResources(owner),
		m_materialResources(owner),
		m_materialShaderDefinitions(owner),
		m_vertexFactoryDefinitions(owner),
		m_passShaderDefinitions(owner),
		m_bufferResources(owner),
		m_variantBytecodeProvider(std::move(bytecodeProvider)) {}

	// The Renderer owns the resident fallback resources, which are never destroyed.
	Result InitializeFallbacks();
	GeometryHandle fallbackGeometry;
	TextureHandle fallbackTexture;
	MaterialHandle fallbackMaterial;

	Result RegisterBuiltinShader(std::span<const std::byte> bytecode, ShaderStage stage, ShaderHandle& handle);

	//------------------------------------------------------
	// Resource registration.
	//------------------------------------------------------
	ResourceRegistrationResult<GeometryHandle> Register(const GeometryDesc& desc);
	ResourceRegistrationResult<TextureHandle> Register(const TextureDesc& desc);
	ResourceRegistrationResult<ShaderHandle> Register(const ShaderDesc& desc);
	ResourceRegistrationResult<PipelineHandle> Register(const PipelineDesc& desc);
	ResourceRegistrationResult<MaterialHandle> Register(const MaterialDesc& desc);
	ResourceRegistrationResult<MaterialHandle> Register(const ShaderMaterialDesc& desc);
	ResourceRegistrationResult<MaterialShaderHandle> Register(const MaterialShaderDesc& desc);
	ResourceRegistrationResult<VertexFactoryHandle> Register(const VertexFactoryDesc& desc);
	ResourceRegistrationResult<PassShaderHandle> Register(const PassShaderDesc& desc);

	//------------------------------------------------------
	// Resource update.
	//------------------------------------------------------
	Result Update(GeometryHandle handle, const GeometryDesc& desc) { return m_geometryResources.Update(handle, desc); }
	Result Update(TextureHandle handle, const TextureDesc& desc) { return m_textureResources.Update(handle, desc); }
	Result UpdateMaterial(MaterialHandle handle, const MaterialDesc& desc);
	Result UpdateMaterial(MaterialHandle handle, const ShaderMaterialDesc& desc);

	//------------------------------------------------------
	// Structured buffer management.
	//------------------------------------------------------
	ResourceRegistrationResult<BufferHandle> CreateStructuredBuffer(backend::Backend& backend, const StructuredBufferDesc& desc)
	{
		return m_bufferResources.CreateStructuredBuffer(backend, desc);
	}

	Result UpdateStructuredBuffer(backend::Backend& backend, BufferHandle handle, std::span<const std::byte> data)
	{
		return m_bufferResources.UpdateStructuredBuffer(backend, handle, data);
	}

	Result ValidateStructuredBuffers(std::span<const MaterialParameter> parameters, const ShaderMetadata& layout);

	//------------------------------------------------------
	// Resource resolution and input validation.
	//------------------------------------------------------
	Result ResolveDrawInputs(
		const RenderObject& object,
		std::size_t objectIndex,
		const DrawSettings& settings,
		DrawInputs& inputs,
		DrawDiagnostic& diagnostic,
		PipelineHandle defaultShadow = {});

	Result ResolveTextureInput(
		TextureHandle selectedHandle,
		const ShaderResourceBinding& requirement,
		TextureHandle& handle,
		TextureContent*& content);
	
	Result ResolveStructuredBuffer(
		std::span<const MaterialParameter> parameters,
		const ShaderResourceBinding& requirement,
		const backend::StructuredBufferGpuData*& outGpuData);

	Result ResolveSampledTexture(
		std::span<const MaterialParameter> parameters,
		const ShaderResourceBinding& requirement,
		SampledTexture& sampled);

	//------------------------------------------------------
	// Command preparation.
	//------------------------------------------------------
	Result PrepareCommands(
		FrameDrawContext& drawContext,
		const PassRecordingInputs& pass,
		std::span<const PlannedDraw> draws,
		const graph::OutputLayout& output,
		std::vector<DrawCommand>& commands);

	//------------------------------------------------------
	// Resource content accessors.
	//------------------------------------------------------
	GeometryContent* FindContent(GeometryHandle handle) { return m_geometryResources.FindRegisteredContent(handle); }
	TextureContent* FindContent(TextureHandle handle) { return m_textureResources.FindRegisteredContent(handle); }
	RenderTargetTextureContent* FindContent(RenderTargetTextureHandle handle) { return m_renderTargetResources.FindForNewUse(handle); }
	ShaderContent* FindContent(ShaderHandle handle) { return m_shaderResources.FindForNewUse(handle); }
	PipelineContent* FindContent(PipelineHandle handle) { return m_pipelineResources.FindForNewUse(handle); }
	MaterialContent* FindContent(MaterialHandle handle) { return m_materialResources.FindForNewUse(handle); }

	//------------------------------------------------------
	// Resource destruction.
	//------------------------------------------------------
	Result Destroy(GeometryHandle handle) { return m_geometryResources.Destroy(handle); }
	Result Destroy(TextureHandle handle) { return m_textureResources.Destroy(handle); }
	Result Destroy(RenderTargetTextureHandle handle) { return m_renderTargetResources.Destroy(handle); }
	Result Destroy(ShaderHandle handle);
	Result Destroy(MaterialShaderHandle handle) { return m_materialShaderDefinitions.Destroy(handle); }
	Result Destroy(PipelineHandle handle);
	Result Destroy(MaterialHandle handle) { return m_materialResources.Destroy(handle); }
	Result Destroy(BufferHandle handle) { return m_bufferResources.Destroy(handle); }

	//------------------------------------------------------
	// Resource lifecycle management.
	//------------------------------------------------------
	void CollectgeometryDestroyed() { m_geometryResources.CollectDestroyed(); }
	void CollectTextureDestroyed() { m_textureResources.CollectDestroyed(); }

	//------------------------------------------------------
	// Resource data accessors.
	//------------------------------------------------------
	Result GetGeometryData(GeometryHandle handle, GeometryData& output) const { return m_geometryResources.GetData(handle, output); }

	//------------------------------------------------------
	// Resource preparation and residency management.
	//------------------------------------------------------
	bool MarkPrepared(GeometryHandle handle, GeometryContent& content) { return m_geometryResources.MarkPrepared(handle, content); }
	bool MarkPrepared(TextureHandle handle, TextureContent& content) { return m_textureResources.MarkPrepared(handle, content); }
	bool MarkPreparationFailed(GeometryHandle handle, GeometryContent& content) { return m_geometryResources.MarkPreparationFailed(handle, content); }
	bool MarkPreparationFailed(TextureHandle handle, TextureContent& content) { return m_textureResources.MarkPreparationFailed(handle, content); }

	//------------------------------------------------------
	// RenderTargetTexture management.
	//------------------------------------------------------
	ResourceRegistrationResult<RenderTargetTextureHandle> CreateRenderTargetTexture(ID3D12Device* device, const RenderTargetTextureDesc& description) { return m_renderTargetResources.Create(device, description); }
	Result ResizeRenderTargetTexture(ID3D12Device* device, RenderTargetTextureHandle handle, std::uint32_t width, std::uint32_t height) { return m_renderTargetResources.Resize(device, handle, width, height); }
	Result QueryRenderTargetTextureInfo(RenderTargetTextureHandle handle, RenderTargetTextureInfo& output) const { return m_renderTargetResources.QueryInfo(handle, output); }
	
	//------------------------------------------------------
	// Logging and diagnostics.
	//------------------------------------------------------
	std::string DescribeTextureUnavailable(TextureHandle handle) const { return m_textureResources.DescribeUnavailable(handle); }
	std::string DescribeRenderTargetTextureUnavailable(RenderTargetTextureHandle handle) const { return m_renderTargetResources.DescribeUnavailable(handle); }

	//------------------------------------------------------
	// Texture readback operations
	//------------------------------------------------------
	ReadbackRequestResult RequestTextureReadback(backend::Backend& backend, const TextureReadbackDesc& desc)
	{
		return m_readbackResources.Register(backend, m_renderTargetResources, desc);
	}

	TextureReadbackRegistry& Readbacks() noexcept { return m_readbackResources; }

	//------------------------------------------------------
	// Shader variant management
	//------------------------------------------------------
	void CollectVariantRequest(
		const RenderObject & object,
		const DrawSettings& settings,
		std::vector<ShaderVariantRequest>& requests);

	void PrepareVariants(std::span<const ShaderVariantRequest> requests);

private:
	GeometryRegistry m_geometryResources;
	TextureRegistry m_textureResources;
	RenderTargetTextureRegistry m_renderTargetResources;
	TextureReadbackRegistry m_readbackResources;

	VersionedRegistry<ShaderHandle, ShaderContent> m_shaderResources;
	VersionedRegistry<PipelineHandle, PipelineContent> m_pipelineResources;
	VersionedRegistry<MaterialHandle, MaterialContent> m_materialResources;

	template<class Desc>
	struct Definition
	{
		Desc desc;
	};

	VersionedRegistry<MaterialShaderHandle, Definition<MaterialShaderDesc>> m_materialShaderDefinitions;
	VersionedRegistry<VertexFactoryHandle, Definition<VertexFactoryDesc>> m_vertexFactoryDefinitions;
	VersionedRegistry<PassShaderHandle, Definition<PassShaderDesc>> m_passShaderDefinitions;

	std::vector<std::pair<ShaderVariantKey, ShaderVariant>> m_shaderVariants;
	std::vector<std::pair<PipelineDesc, PipelineHandle>> m_sharedPipelines;

	BufferRegistry m_bufferResources;

	ShaderVariantBytecodeProvider m_variantBytecodeProvider;
	std::vector<std::pair<ShaderVariantRequest, std::string>> m_variantPreparationErrors;

private:
	Result ValidateMaterialPipelines(const MaterialDesc& desc);

	Result InitializeShaderMaterial(
		const ShaderMaterialDesc& desc,
		MaterialContent& content);
	
	Result GetVariantSources(
		const ShaderVariantKey& key,
		ShaderVariantSources& sources);
	
	std::optional<ShaderVariant> FindShaderVariant(const ShaderVariantKey& key) const;

	Result GetVariantRequest(
		const MaterialContent& material,
		const RenderObject& object,
		const DrawSettings& settings,
		std::optional<ShaderVariantRequest>& request);

	Result PrepareVariant(const ShaderVariantRequest& request);

	ResourceRegistrationResult<PipelineHandle> RegisterVariantPipeline(
		const ShaderVariantRequest& request,
		const ShaderVariant& shaders);

	std::string DescribeVariantFailure(
		const ShaderVariantRequest& request,
		const char* defaultMessage) const;

	PipelineHandle FindVariantPipeline(const PipelineDesc& desc) const;

	Result GetOrCreatePipelineVariant(
		const DrawInputs& inputs,
		const DrawDiagnostic& diagnostic,
		const graph::OutputLayout& output,
		backend::Backend& backend,
		PipelineVariant*& result);

	Result PrepareConstantBindings(
		const FrameRenderData& frame,
		const PassRecordingInputs& pass,
		const RenderObject& object,
		const DrawInputs& inputs,
		FrameDrawContext& drawContext,
		std::array<backend::ConstantAllocation, kLightInformationRegister + 1>& commonAllocations,
		DrawCommand& command);

	Result PrepareSrvBindings(
		const DrawInputs& inputs,
		FrameDrawContext& drawContext,
		const PassRecordingInputs& pass,
		DrawCommand& command);
};

Result ValidateFrameInputs(const FrameRenderData& frame);

} // namespace rendering::detail
