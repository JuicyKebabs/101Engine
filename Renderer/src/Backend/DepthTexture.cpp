#include "DepthTexture.h"
#include "ApiResult.h"

namespace rendering::backend
{

Result DepthTexture::Ensure(
	ID3D12Device* device,
	UINT width,
	UINT height,
	bool allowSampling,
	UINT arraySize)
{
	if (!device)
	{
		return { false, "DepthTexture: device is null." };
	}

	if (width == 0 || height == 0)
	{
		return { false, "DepthTexture: width and height must be non-zero." };
	}

	const bool isArray = arraySize != 0;

	if (arraySize > D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION || (isArray && !allowSampling))
	{
		return {false, "DepthTexture: invalid sampled depth array."};
	}

	const UINT sliceCount = isArray ? arraySize : 1;

	// Reconstruction is not supported.
	if (m_resource)
	{
		auto desc = m_resource->GetDesc();

		const bool sameExtent = desc.Width == width && desc.Height == height && desc.DepthOrArraySize == sliceCount;
		
		if (!sameExtent || allowSampling != AllowsSampling() || m_isArray != isArray)
		{
			return { false, "DepthTexture: existing resource dimensions do not match requested dimensions." };
		}

		return {};
	}

	D3D12_HEAP_PROPERTIES heapProps{};
	heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

	D3D12_RESOURCE_DESC resourceDesc{};
	resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
	resourceDesc.Width = width;
	resourceDesc.Height = height;
	resourceDesc.DepthOrArraySize = static_cast<UINT16>(sliceCount);
	resourceDesc.MipLevels = 1;
	resourceDesc.Format = allowSampling ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_D32_FLOAT;
	resourceDesc.SampleDesc.Count = 1;
	resourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

	if (!allowSampling)
	{
		resourceDesc.Flags |= D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
	}

	D3D12_CLEAR_VALUE clearValue{};
	clearValue.Format = DXGI_FORMAT_D32_FLOAT;
	clearValue.DepthStencil.Depth = 1.0f;
	clearValue.DepthStencil.Stencil = 0;

	Microsoft::WRL::ComPtr<ID3D12Resource> resource;

	auto hr = device->CreateCommittedResource(
		&heapProps,
		D3D12_HEAP_FLAG_NONE,
		&resourceDesc,
		D3D12_RESOURCE_STATE_DEPTH_WRITE,
		&clearValue,
		IID_PPV_ARGS(&resource));

	if (FAILED(hr))
	{
		return MakeApiFailure("DepthTexture: CreateCommittedResource", hr);
	}

	Result result = m_dsvHeap.Initialize(
		device,
		D3D12_DESCRIPTOR_HEAP_TYPE_DSV,
		sliceCount,
		false);

	if (!result.IsSuccess())
	{
		return result;
	}

	for (UINT slice = 0; slice < sliceCount; ++slice)
	{
		D3D12_CPU_DESCRIPTOR_HANDLE handle{};

		result = m_dsvHeap.GetCpuHandle(slice, handle);

		if (!result.IsSuccess())
		{
			return result;
		}

		D3D12_DEPTH_STENCIL_VIEW_DESC viewDesc{};
		viewDesc.Format = DXGI_FORMAT_D32_FLOAT;
		viewDesc.ViewDimension = isArray ? D3D12_DSV_DIMENSION_TEXTURE2DARRAY : D3D12_DSV_DIMENSION_TEXTURE2D;

		if (isArray)
		{
			viewDesc.Texture2DArray.FirstArraySlice = slice;
			viewDesc.Texture2DArray.ArraySize = 1;
		}

		device->CreateDepthStencilView(resource.Get(), &viewDesc, handle);
	}

	hr = device->GetDeviceRemovedReason();

	if (FAILED(hr))
	{
		return MakeApiFailure("DepthTexture: CreateDepthStencilView", hr);
	}

	// Initialization for sampling.
	if (allowSampling)
	{
		// The same typeless storage has a typed DSV and a typed scalar SRV.
		// State transitions and Graph dependency validation remain mandatory.
		result = m_srvHeap.Initialize(
			device,
			D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
			1,
			false);

		if (!result.IsSuccess())
		{
			return result;
		}

		result = m_srvHeap.GetCpuHandle(0, m_srvHandle);

		if (!result.IsSuccess())
		{
			return result;
		}

		D3D12_SHADER_RESOURCE_VIEW_DESC sampleDescription;
		sampleDescription = {};
		sampleDescription.Format = DXGI_FORMAT_R32_FLOAT;
		sampleDescription.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

		if (isArray)
		{
			sampleDescription.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
			sampleDescription.Texture2DArray.ArraySize = sliceCount;
			sampleDescription.Texture2DArray.MipLevels = 1;
		}
		else
		{
			sampleDescription.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			sampleDescription.Texture2D.MipLevels = 1;
		}

		device->CreateShaderResourceView(resource.Get(), &sampleDescription, m_srvHandle);

		const HRESULT sampleStatus = device->GetDeviceRemovedReason();

		if (FAILED(sampleStatus))
		{
			return MakeApiFailure("DepthTexture: CreateShaderResourceView", sampleStatus);
		}
	}

	m_resource = std::move(resource);
	m_sliceCount = sliceCount;
	m_isArray = isArray;

	return {};
}

D3D12_CPU_DESCRIPTOR_HANDLE DepthTexture::Dsv(UINT slice) const noexcept
{
	D3D12_CPU_DESCRIPTOR_HANDLE handle{};
	if (slice < m_sliceCount)
	{
		// The heap and all slice descriptors are immutable after Ensure succeeds.
		(void)m_dsvHeap.GetCpuHandle(slice, handle);
	}

	return handle;
}

}
