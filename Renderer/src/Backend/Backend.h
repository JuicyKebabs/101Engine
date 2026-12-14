#pragma once

#include "Renderer/RendererConfiguration.h"
#include "Renderer/WindowOutput.h"

#include "Device.h"
#include "CommandQueue.h"
#include "CommandContext.h"
#include "SwapChain.h"

#include "GeometryGpuData.h"
#include "Resource/GeometryRegistry.h"
#include "UploadBatch.h"
#include "FrameResources.h"

#include <array>
#include <memory>
#include <cstdint>
#include <span>

//-----------------------------------------------------------------------------------------
// Backend class
// Represents the rendering backend, which manages the DirectX 12 resources and operations.
// Whole DirectX 12 functions are encapsulated in this class.
//-----------------------------------------------------------------------------------------

namespace rendering { struct PixelRect; }

namespace rendering::backend
{

class RenderTargetTextureGpuData;
class TextureReadbackTransfer;

class Backend
{
public:
	Result Initialize(const RendererConfiguration& configuration);
	void Finalize() noexcept;

	[[nodiscard]] ID3D12Device* GetNativeDevice() const noexcept
	{
		return m_device.GetNativeDevice();
	}

	//---------------------------------------------------------------
	// Command related operations
	//---------------------------------------------------------------
	Result BeginFrameCommands();
	QueueSubmissionResult SubmitFrameCommands();
	Result WaitForFrameCompletion();
	[[nodiscard]]
	CommandContext& GetFrameCommandContext() noexcept { return m_graphicsContext; }

	//---------------------------------------------------------------
	// Window output management
	//---------------------------------------------------------------

	// Create the swapchain and reserve the handle for the given Win32 window output description.
	WindowOutputCreationResult CreateWindowOutput(const Win32WindowOutputDesc& outputDesc);
	Result ResizeWindowOutput(WindowOutputHandle handle, std::uint32_t width, std::uint32_t height);
	Result GetWindowOutputSize(WindowOutputHandle handle, std::uint32_t& width, std::uint32_t& height) const;

	// Synchronous boundary for output replacement. Does not permit API reentry.
	Result WaitIdle();

	Result GetCurrentWindowTexture(WindowOutputHandle handle, BackBufferInfo& output) const;
	Result QueryTextureInfo(ID3D12Resource* resource, BackBufferInfo& output) const;
	void CommitTextureState(ID3D12Resource* resource, D3D12_RESOURCE_STATES state) noexcept;

	// Present the swapchain assigned to the given window output handle.
	Result Present(WindowOutputHandle handle);

	// Check if there is a valid window output for the given handle.
	[[nodiscard]]
	bool IsWindowOutputValid(WindowOutputHandle handle) const noexcept;

	//---------------------------------------------------------------
	// Frame resource management
	//---------------------------------------------------------------
	Result EnsureFrameCapacity(UINT constantBytes, UINT descriptorCount);
	Result BeginFrameResources();
	Result EndFrameResources();

	[[nodiscard]] bool HasPendingFrameResources() const noexcept { return m_frameActive; }

	Result AllocateConstants(std::span<const std::byte> data, ConstantAllocation& output);
	Result AllocateFrameStructuredSrv(std::span<const std::byte> data, UINT stride, D3D12_GPU_DESCRIPTOR_HANDLE& output);
	Result CopyFrameDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE source, D3D12_GPU_DESCRIPTOR_HANDLE& output);

	[[nodiscard]] ID3D12DescriptorHeap* GetFrameDescriptorHeap() const noexcept { return m_frameResources.GetDescriptorHeap(); }

	//---------------------------------------------------------------
	// Texture readback operations
	//---------------------------------------------------------------
	Result PlanTextureReadback(
		const RenderTargetTextureGpuData& source,
		const PixelRect& region,
		TextureReadbackTransfer& transfer) const;

	Result PrepareTextureReadback(TextureReadbackTransfer& transfer);

	// The caller must first confirm completion of the recorded texture copy.
	Result ReadTextureReadback(TextureReadbackTransfer& transfer, std::span<std::byte> destination);

	//--------------------------------------------------------------
	// Resource uploading
	//--------------------------------------------------------------

	// Resource upload related functions. Only one upload batch is supported for now.
	[[nodiscard]] Result CollectUploads();
	[[nodiscard]] Result BeginUploads();
	[[nodiscard]] QueueSubmissionResult SubmitUploadsAndWait();
	[[nodiscard]] Result CancelUploads()
	{
		return m_uploadBatch.Cancel();
	}
	[[nodiscard]] bool HasPendingUploads() const noexcept
	{
		return m_uploadBatch.IsRecording() || m_uploadBatch.IsInFlight();
	}

	// Add a resource for uploading.
	[[nodiscard]] Result AddGeometryUpload(const GeometryGpuData& gpu, std::unique_ptr<GeometryUploadData>& upload)
	{
		return m_uploadBatch.AddGeometry(gpu, upload);
	}
	[[nodiscard]] Result AddTextureUpload(const TextureGpuData& gpu, std::unique_ptr<TextureUploadData>& upload)
	{
		return m_uploadBatch.AddTexture(gpu, upload);
	}

	// Generate GPU data for resources from CPU data.
	// Generation is done before uploading.
	[[nodiscard]] Result PrepareGeometry(
		const detail::GeometryCpuData& cpu,
		std::unique_ptr<GeometryGpuData>& gpu,
		std::unique_ptr<GeometryUploadData>& upload);

	[[nodiscard]] Result PrepareTexture(
		const detail::TextureCpuData& cpu,
		std::unique_ptr<TextureGpuData>& gpu,
		std::unique_ptr<TextureUploadData>& upload);

private:
	Device m_device;
	CommandQueue m_graphicsQueue;
	CommandContext m_graphicsContext;

	// Frame resources are used for per-frame allocations and descriptor management.
	FrameResources m_frameResources;
	bool m_frameActive = false;					// If a frame is currently active and has not been finalized.
	bool m_frameCommandsNeedDiscard = false;	// If the frame still has unsubmitted commands.
	bool m_frameCompletionUnknown = false;		// If it's unable to confirm GPU completion for the frame (Don't allow refreshing).
	std::uint64_t m_frameFence = 0;

	// Only one window output is supported for now.
	// Making them pair of arrays for multiple window outputs in the future.
	SwapChain m_windowSwapChain;
	WindowOutputHandle m_windowOutputHandle{};

	UploadBatch m_uploadBatch; // For resource uploads.

private:
	// Handles failures when GPU completion cannot be confirmed
	// after command submission or presentation.
	Result HandleSubmissionFailure(Result failure);
};

} // namespace rendering::backend
