// Grow complete replacement allocations before recording, then allocate monotonically.
// Constants and descriptor slots have separate capacities and hard limits.
// GPU completion is required before resetting offsets.

#include "FrameResources.h"
#include "Failure.h"

#include <algorithm>
#include <array>
#include <new>
#include <stdexcept>

namespace rendering::backend
{

namespace
{

constexpr UINT MaximumConstantBytes = 64 * 1024 * 1024;
constexpr UINT MaximumDescriptorCount = 65536;

Result ClassifyDeviceFailure(Device& device, Result failure)
{
	Result deviceStatus = device.CheckStatus();

	if (!deviceStatus.IsSuccess())
	{
		deviceStatus.message = failure.message + "\n" + deviceStatus.message;
		return deviceStatus;
	}

	return failure;
}

// Grow geometrically up to a validated hard limit and never shrink on a smaller later frame.
// Capacity is retained for reuse; allocation offsets are reset after completion.
UINT GrowthCapacity(UINT current, UINT required, UINT maximum)
{
	UINT capacity = (std::max)(current, UINT{1});

	while (capacity < required)
	{
		capacity = capacity > maximum / 2 ? maximum : capacity * 2;
	}

	return capacity;
}

} // namespace

Result FrameResources::Initialize(Device* device, UINT constantBytes, UINT descriptorCount)
{
	if (!device || !device->IsInitialized())
	{
		return detail::Fail("FrameResources: initialized Device required.");
	}

	if (m_device)
	{
		return detail::Fail("FrameResources: already initialized.");
	}

	if (constantBytes == 0 || descriptorCount == 0)
	{
		return detail::Fail("FrameResources: initial capacities must be nonzero.");
	}

	m_device = device;
	Result prepared = EnsureCapacity(constantBytes, descriptorCount);

	if (!prepared.IsSuccess())
	{
		Finalize();
	}

	return prepared;
}

// Precondition: previous GPU use is complete and this frame has allocated nothing yet.
// Create replacement Buffer/Heap privately, then commit all ownership.
// If preparation fails, old allocations remain intact and no previously handed-out addresses change.
Result FrameResources::EnsureCapacity(UINT constantBytes, UINT descriptorCount)
{
	if (!m_device || !m_device->IsInitialized())
	{
		return detail::Fail("FrameResources: Device is unavailable.");
	}

	const bool hasAllocations = m_constantOffset != 0 || m_descriptorOffset != 0;

	if (hasAllocations)
	{
		return detail::Fail("FrameResources: capacity cannot change after allocation begins.");
	}

	if (constantBytes > MaximumConstantBytes || descriptorCount > MaximumDescriptorCount)
	{
		return detail::Fail("FrameResources: constant or Descriptor hard limit exceeded.");
	}

	const UINT currentConstantBytes = m_constants ? static_cast<UINT>(m_constants->GetSize()) : 0;
	const UINT desiredConstantBytes = GrowthCapacity(currentConstantBytes, constantBytes, MaximumConstantBytes);
	const UINT desiredDescriptors = GrowthCapacity(m_descriptorCapacity, descriptorCount, MaximumDescriptorCount);

	try
	{
		std::unique_ptr<Buffer> replacementConstants;

		if (!m_constants || desiredConstantBytes > currentConstantBytes)
		{
			replacementConstants = std::make_unique<Buffer>();
			Result created =
				replacementConstants->Initialize(
					m_device->GetNativeDevice(),
					desiredConstantBytes,
					BufferMemory::Upload);

			if (!created.IsSuccess())
			{
				return ClassifyDeviceFailure(*m_device, std::move(created));
			}
		}

		std::unique_ptr<DescriptorHeap> replacementDescriptors;

		if (!m_descriptors || desiredDescriptors > m_descriptorCapacity)
		{
			replacementDescriptors = std::make_unique<DescriptorHeap>();
			Result created =
				replacementDescriptors->Initialize(
					m_device->GetNativeDevice(),
					D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
					desiredDescriptors,
					true);

			if (!created.IsSuccess())
			{
				return ClassifyDeviceFailure(*m_device, std::move(created));
			}
		}

		// No GPU references have been handed out, so all replacements can commit together.
		if (replacementConstants)
		{
			m_constants = std::move(replacementConstants);
		}

		if (replacementDescriptors)
		{
			m_descriptors = std::move(replacementDescriptors);
		}

		m_descriptorCapacity = desiredDescriptors;
		return {};
	}
	catch (const std::bad_alloc&)
	{
		return detail::Fail("FrameResources: capacity allocation failed.");
	}
	catch (const std::length_error&)
	{
		return detail::Fail("FrameResources: capacity is unsupported.");
	}
}

void FrameResources::Finalize() noexcept
{
	ResetAfterCompletion();
	m_descriptors.reset();
	m_constants.reset();
	m_device = nullptr;
	m_descriptorCapacity = 0;
}

// The caller, not this small helper, proves Fence completion.
// Resetting offsets while commands are pending would let the CPU overwrite Camera data or SRVs still in use.
void FrameResources::ResetAfterCompletion() noexcept
{
	m_constantOffset = 0;
	m_descriptorOffset = 0;
}

// Reserve a fresh 256-byte-aligned range and zero its padding.
// Return the GPU address only after writes succeed; never wrap around onto another View's constants.
// A single binding is also constrained by DX12's constant-buffer size limit.
Result FrameResources::AllocateConstants(std::span<const std::byte> data, ConstantAllocation& output)
{
	constexpr UINT maximumBufferBytes = D3D12_REQ_CONSTANT_BUFFER_ELEMENT_COUNT * 16;
	if (data.size() > maximumBufferBytes)
	{
		return detail::Fail("FrameResources: invalid constant block size.");
	}

	return AllocateUpload(data, output);
}

Result FrameResources::AllocateUpload(std::span<const std::byte> data, ConstantAllocation& output)
{
	constexpr UINT alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
	if (!m_device || !m_constants)
	{
		return detail::Fail("FrameResources: upload storage is unavailable.");
	}

	if (data.empty() || data.size() > MaximumConstantBytes)
	{
		return detail::Fail("FrameResources: invalid upload block size.");
	}

	const UINT paddedBytes = (static_cast<UINT>(data.size()) + alignment - 1) & ~(alignment - 1);

	if (m_constantOffset > m_constants->GetSize() || paddedBytes > m_constants->GetSize() - m_constantOffset)
	{
		return detail::Fail("Frame upload capacity exceeded.");
	}

	Result written = m_constants->WriteAt(m_constantOffset, data);

	if (!written.IsSuccess())
	{
		return ClassifyDeviceFailure(*m_device, std::move(written));
	}

	const UINT paddingBytes = paddedBytes - static_cast<UINT>(data.size());

	if (paddingBytes != 0)
	{
		const std::array<std::byte, alignment> zeros{};
		written = 
			m_constants->WriteAt(
				m_constantOffset + data.size(),
				std::span<const std::byte>(zeros.data(),paddingBytes));

		if (!written.IsSuccess())
		{
			return ClassifyDeviceFailure(*m_device, std::move(written));
		}
	}

	ConstantAllocation allocation;
	allocation.gpuAddress = m_constants->GetNativeResource()->GetGPUVirtualAddress() + m_constantOffset;
	allocation.sizeInBytes = paddedBytes;
	output = allocation;
	m_constantOffset += paddedBytes;
	return {};
}

Result FrameResources::GetDescriptorSlot(D3D12_CPU_DESCRIPTOR_HANDLE& cpu, D3D12_GPU_DESCRIPTOR_HANDLE& gpu) const
{
	if (!m_device || !m_descriptors)
	{
		return detail::Fail("FrameResources: Descriptor storage is unavailable.");
	}

	if (m_descriptorOffset >= m_descriptorCapacity)
	{
		return detail::Fail("Frame descriptor capacity exceeded.");
	}

	Result found = m_descriptors->GetCpuHandle(m_descriptorOffset, cpu);

	if (!found.IsSuccess())
	{
		return found;
	}

	return m_descriptors->GetGpuHandle(m_descriptorOffset, gpu);
}

Result FrameResources::AllocateStructuredSrv(
	std::span<const std::byte> data,
	UINT stride,
	D3D12_GPU_DESCRIPTOR_HANDLE& output)
{
	// Each upload starts at a 256-byte boundary. A stride that divides this
	// alignment represents any allocation start as an integer FirstElement.
	constexpr UINT alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
	const bool validStride = stride >= 4 && stride % 4 == 0 && alignment % stride == 0;

	if (!validStride || data.size() % stride != 0)
	{
		return detail::Fail("FrameResources: unsupported frame StructuredBuffer stride or byte size.");
	}

	D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
	D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
	const Result found = GetDescriptorSlot(cpu, gpu);

	if (!found.IsSuccess())
	{
		return found;
	}

	const auto firstElement = m_constantOffset / stride;
	ConstantAllocation allocation;
	const Result written = AllocateUpload(data, allocation);

	if (!written.IsSuccess())
	{
		return written;
	}

	D3D12_SHADER_RESOURCE_VIEW_DESC description{};
	description.Format = DXGI_FORMAT_UNKNOWN;
	description.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
	description.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	description.Buffer.FirstElement = firstElement;
	description.Buffer.NumElements = static_cast<UINT>(data.size() / stride);
	description.Buffer.StructureByteStride = stride;
	m_device->GetNativeDevice()->CreateShaderResourceView(m_constants->GetNativeResource(), &description, cpu);

	const Result status = m_device->CheckStatus();

	if (!status.IsSuccess())
	{
		return status;
	}

	output = gpu;
	++m_descriptorOffset;

	return {};
}

// Copy one CPU SRV description into a fresh shader-visible frame slot.
Result FrameResources::CopyDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE source, D3D12_GPU_DESCRIPTOR_HANDLE& output)
{
	if (!source.ptr)
	{
		return detail::Fail("FrameResources: source Descriptor is null.");
	}

	D3D12_CPU_DESCRIPTOR_HANDLE destinationCpu{};
	D3D12_GPU_DESCRIPTOR_HANDLE destinationGpu{};
	const Result found = GetDescriptorSlot(destinationCpu, destinationGpu);
	if (!found.IsSuccess())
	{
		return found;
	}

	m_device->GetNativeDevice()->CopyDescriptorsSimple(
		1,
		destinationCpu,
		source,
		D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

	output = destinationGpu;
	++m_descriptorOffset;
	return {};
}

} // namespace rendering::backend
