#include "PreCompiled.h"
#include "DXRHIResources.h"

#include "DX12/Final/DXCore.h"
#include "DX12/Final/DXCommandContext.h"
#include "DX12/Final/DXSamplerDesc.h"
#include "DX12/Final/DXConversions.h"
#include "DX12/DXFormat.h"
#include "Graphics/RHI/RHIValidation.h"
#include "DX12/Final/DXBindlessDescriptorHeap.h"

namespace RS::DX12
{
	// =================================================== Buffer ===================================================
	bool DXRHIBufferResource::Init(const RHI::BufferDesc& desc, const void* pInitialData)
	{
		Destroy();
		m_Desc = desc;
		m_ElementCount = (uint32_t)desc.elementCount;
		m_ElementSize = desc.elementSize;
		m_BufferSize = (size_t)desc.GetSizeInBytes();

		const bool accelerationStructure = HasAnyFlag(desc.usage, RHI::BufferUsage::AccelerationStructure);
		D3D12_RESOURCE_STATES initialState = accelerationStructure ? D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE : D3D12_RESOURCE_STATE_COMMON;
		switch (desc.memoryType)
		{
		case RHI::MemoryType::Upload:
			m_HeapType = D3D12_HEAP_TYPE_UPLOAD;
			initialState = D3D12_RESOURCE_STATE_GENERIC_READ; // Required for upload heaps.
			break;
		case RHI::MemoryType::Readback:
			m_HeapType = D3D12_HEAP_TYPE_READBACK;
			initialState = D3D12_RESOURCE_STATE_COPY_DEST; // Required for readback heaps.
			break;
		default:
			m_HeapType = D3D12_HEAP_TYPE_DEFAULT;
			break;
		}

		// Acceleration structures are written by the build like an unordered access resource.
		m_ResourceFlags = HasAnyFlag(desc.usage, RHI::BufferUsage::UnorderedAccess) || accelerationStructure ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
		D3D12_RESOURCE_DESC resourceDesc = DescribeBuffer();

		CD3DX12_HEAP_PROPERTIES heapProps(m_HeapType);
		HRESULT hr = DXCore::GetDevice()->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &resourceDesc, initialState, nullptr, IID_PPV_ARGS(&m_pResource));
		if (FAILED(hr))
		{
			DXCore::GetDXDevice()->CheckLost("creating a buffer");
			RS_LOG_ERROR("[DX12] CreateCommittedResource failed for buffer '{}' ({} bytes, heap: {}, hr: 0x{:08X}).", desc.name, m_BufferSize, (uint32)m_HeapType, (uint32)hr);
			return false;
		}

		m_Alive = true;
		m_UsageState = initialState;
		m_GpuVirtualAddress = m_pResource->GetGPUVirtualAddress();
		m_pResource->SetName(Utils::ToWString(desc.name).c_str());

		if (pInitialData)
		{
			if (m_HeapType == D3D12_HEAP_TYPE_UPLOAD)
			{
				// Upload memory is CPU visible, so write it directly.
				void* pMapped = nullptr;
				D3D12_RANGE readRange = { 0, 0 };
				if (FAILED(m_pResource->Map(0, &readRange, &pMapped)))
				{
					RS_LOG_ERROR("[DX12] Failed to map upload buffer '{}' to write its initial data.", desc.name);
					return false;
				}
				memcpy(pMapped, pInitialData, m_BufferSize);
				m_pResource->Unmap(0, nullptr);
			}
			else
			{
				// Copy through upload memory and wait, such that the data can be freed by the caller.
				DXCommandContext& context = DXCommandContext::Begin(L"Initialize Buffer");
				DXDynAlloc mem = context.ReserveUploadMemory(m_BufferSize);
				memcpy(mem.DataPtr, pInitialData, m_BufferSize);
				context.TransitionResource(*this, D3D12_RESOURCE_STATE_COPY_DEST, true);
				context.GetCommandList()->CopyBufferRegion(m_pResource.Get(), 0, mem.Buffer.GetResource(), mem.Offset, m_BufferSize);
				context.TransitionResource(*this, D3D12_RESOURCE_STATE_GENERIC_READ, true);
				context.Finish(true);
			}
		}

		CreateDerivedViews();
		return true;
	}

	void DXRHIBufferResource::CreateDerivedViews()
	{
		if (HasAnyFlag(m_Desc.usage, RHI::BufferUsage::AccelerationStructure))
			return; // Its only view is the bindless acceleration structure view (DXRHIBufferView).

		const bool isRaw = HasAnyFlag(m_Desc.usage, RHI::BufferUsage::Raw);
		const bool isTyped = m_Desc.format != Format::UNKNOWN;
		const DXGI_FORMAT typedFormat = isTyped ? ToDXFormat(m_Desc.format) : DXGI_FORMAT_UNKNOWN;

		if (HasAnyFlag(m_Desc.usage, RHI::BufferUsage::ShaderResource))
		{
			D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
			srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
			srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			if (isRaw)
			{
				srvDesc.Format = DXGI_FORMAT_R32_TYPELESS;
				srvDesc.Buffer.NumElements = (UINT)(m_BufferSize / 4);
				srvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
			}
			else if (isTyped)
			{
				srvDesc.Format = typedFormat;
				srvDesc.Buffer.NumElements = m_ElementCount;
			}
			else
			{
				srvDesc.Format = DXGI_FORMAT_UNKNOWN;
				srvDesc.Buffer.NumElements = m_ElementCount;
				srvDesc.Buffer.StructureByteStride = m_ElementSize;
			}

			if (m_SRV.ptr == D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN)
				m_SRV = DXCore::AllocateDescriptor(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
			DXCore::GetDevice()->CreateShaderResourceView(m_pResource.Get(), &srvDesc, m_SRV);
		}

		if (HasAnyFlag(m_Desc.usage, RHI::BufferUsage::UnorderedAccess))
		{
			D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
			uavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
			if (isRaw)
			{
				uavDesc.Format = DXGI_FORMAT_R32_TYPELESS;
				uavDesc.Buffer.NumElements = (UINT)(m_BufferSize / 4);
				uavDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
			}
			else if (isTyped)
			{
				uavDesc.Format = typedFormat;
				uavDesc.Buffer.NumElements = m_ElementCount;
			}
			else
			{
				uavDesc.Format = DXGI_FORMAT_UNKNOWN;
				uavDesc.Buffer.NumElements = m_ElementCount;
				uavDesc.Buffer.StructureByteStride = m_ElementSize;
			}

			if (m_UAV.ptr == D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN)
				m_UAV = DXCore::AllocateDescriptor(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
			DXCore::GetDevice()->CreateUnorderedAccessView(m_pResource.Get(), nullptr, &uavDesc, m_UAV);
		}
	}

	DXRHIBuffer::~DXRHIBuffer()
	{
		if (m_pMappedData && m_Resource.GetResource())
			m_Resource.GetResource()->Unmap(0, nullptr);
		m_pMappedData = nullptr;
	}

	void* DXRHIBuffer::Map()
	{
		RS_RHI_VERIFY(m_Desc.memoryType != RHI::MemoryType::GPU, nullptr, "Buffer::Map: '{}' is in GPU memory and cannot be mapped. Use Upload or Readback memory.", m_Desc.name);
		RS_RHI_VERIFY(m_Resource.GetResource() != nullptr, nullptr, "Buffer::Map: '{}' has no resource.", m_Desc.name);

		if (m_Desc.memoryType == RHI::MemoryType::Upload)
		{
			// Upload buffers stay mapped for their whole life time, which is allowed and cheap.
			if (!m_pMappedData)
			{
				D3D12_RANGE readRange = { 0, 0 }; // The CPU does not read upload memory.
				HRESULT hr = m_Resource.GetResource()->Map(0, &readRange, &m_pMappedData);
				if (FAILED(hr))
					DXCore::GetDXDevice()->CheckLost("mapping an upload buffer");
				RS_RHI_VERIFY(SUCCEEDED(hr), nullptr, "Buffer::Map: Map failed for '{}' (hr: 0x{:08X}).", m_Desc.name, (uint32)hr);
			}
			m_IsMapped = true;
			return m_pMappedData;
		}

		// Readback: map the whole range for reading.
		RS_RHI_VERIFY(!m_IsMapped, m_pMappedData, "Buffer::Map: '{}' is already mapped.", m_Desc.name);
		HRESULT hr = m_Resource.GetResource()->Map(0, nullptr, &m_pMappedData);
		if (FAILED(hr))
			DXCore::GetDXDevice()->CheckLost("mapping a readback buffer");
		RS_RHI_VERIFY(SUCCEEDED(hr), nullptr, "Buffer::Map: Map failed for '{}' (hr: 0x{:08X}).", m_Desc.name, (uint32)hr);
		m_IsMapped = true;
		return m_pMappedData;
	}

	void DXRHIBuffer::Unmap()
	{
		if (!m_IsMapped)
		{
			RS_RHI_LOG_WARNING("Buffer::Unmap: '{}' is not mapped.", m_Desc.name);
			return;
		}
		m_IsMapped = false;

		if (m_Desc.memoryType == RHI::MemoryType::Readback)
		{
			D3D12_RANGE writtenRange = { 0, 0 }; // The CPU did not write anything.
			m_Resource.GetResource()->Unmap(0, &writtenRange);
			m_pMappedData = nullptr;
		}
	}

	RHI::ResourceState DXRHIBuffer::GetCurrentState() const
	{
		return FromDXResourceState(m_Resource.GetUsageState());
	}

	// =================================================== Texture ===================================================
	DXRHITextureResource::DXRHITextureResource()
	{
		m_SRV.ptr = D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN;
		m_RTV.ptr = D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN;
		m_DSV.ptr = D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN;
		m_DSVReadOnly.ptr = D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN;
		for (D3D12_CPU_DESCRIPTOR_HANDLE& handle : m_UAVs)
			handle.ptr = D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN;
	}

	bool DXRHITextureResource::Init(const RHI::TextureDesc& desc)
	{
		Destroy();

		m_ViewFormat = ToDXFormat(desc.format);
		if (m_ViewFormat == DXGI_FORMAT_UNKNOWN)
		{
			RS_LOG_ERROR("[DX12] Texture '{}' has a format ({}) without a DXGI equivalent.", desc.name, RS::ToString(desc.format));
			return false;
		}

		m_MipCount = desc.mipLevels;
		if (m_MipCount > MaxMips)
		{
			RS_LOG_ERROR("[DX12] Texture '{}' has {} mips, the DX12 backend supports at most {}.", desc.name, m_MipCount, MaxMips);
			return false;
		}

		UINT flags = D3D12_RESOURCE_FLAG_NONE;
		if (HasAnyFlag(desc.usage, RHI::TextureUsage::RenderTarget))
			flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
		if (HasAnyFlag(desc.usage, RHI::TextureUsage::DepthStencil))
		{
			flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
			if (!HasAnyFlag(desc.usage, RHI::TextureUsage::ShaderResource))
				flags |= D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
		}
		if (HasAnyFlag(desc.usage, RHI::TextureUsage::UnorderedAccess))
			flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

		// DescribeTex2D also uses the typeless base format, such that views of other compatible formats are possible.
		D3D12_RESOURCE_DESC resourceDesc = DescribeTex2D(desc.width, desc.height, desc.arraySize, desc.mipLevels, m_ViewFormat, flags);
		resourceDesc.SampleDesc.Count = desc.sampleCount;
		resourceDesc.SampleDesc.Quality = 0;

		D3D12_CLEAR_VALUE clearValue = {};
		const bool hasClearValue = HasAnyFlag(desc.usage, RHI::TextureUsage::RenderTarget | RHI::TextureUsage::DepthStencil);
		if (HasAnyFlag(desc.usage, RHI::TextureUsage::DepthStencil))
		{
			clearValue.Format = GetDSVFormat(m_ViewFormat);
			clearValue.DepthStencil.Depth = desc.clearValue.depth;
			clearValue.DepthStencil.Stencil = desc.clearValue.stencil;
		}
		else
		{
			clearValue.Format = m_ViewFormat;
			for (int i = 0; i < 4; ++i)
				clearValue.Color[i] = desc.clearValue.color[i];
		}

		CD3DX12_HEAP_PROPERTIES heapProps(D3D12_HEAP_TYPE_DEFAULT);
		HRESULT hr = DXCore::GetDevice()->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &resourceDesc,
			D3D12_RESOURCE_STATE_COMMON, hasClearValue ? &clearValue : nullptr, IID_PPV_ARGS(&m_pResource));
		if (FAILED(hr))
		{
			DXCore::GetDXDevice()->CheckLost("creating a texture");
			RS_LOG_ERROR("[DX12] CreateCommittedResource failed for texture '{}' ({}x{}, {}, hr: 0x{:08X}).",
				desc.name, desc.width, desc.height, RS::ToString(desc.format), (uint32)hr);
			return false;
		}

		m_Alive = true;
		m_UsageState = D3D12_RESOURCE_STATE_COMMON;
		m_GpuVirtualAddress = D3D12_GPU_VIRTUAL_ADDRESS_NULL;
		m_pResource->SetName(Utils::ToWString(desc.name).c_str());

		CreateViews(desc);
		return true;
	}

	void DXRHITextureResource::CreateViews(const RHI::TextureDesc& desc)
	{
		ID3D12Device* pDevice = DXCore::GetDevice();
		const bool isMS = desc.sampleCount > 1;
		const bool isArray = desc.dimension == RHI::TextureDimension::Texture2DArray;
		const bool isCube = desc.dimension == RHI::TextureDimension::TextureCube;
		const bool isDepth = HasAnyFlag(desc.usage, RHI::TextureUsage::DepthStencil);

		if (HasAnyFlag(desc.usage, RHI::TextureUsage::ShaderResource))
		{
			D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
			srvDesc.Format = isDepth ? GetDepthFormat(m_ViewFormat) : m_ViewFormat;
			srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			if (isCube)
			{
				srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
				srvDesc.TextureCube.MipLevels = m_MipCount;
			}
			else if (isArray)
			{
				srvDesc.ViewDimension = isMS ? D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY : D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
				srvDesc.Texture2DArray.MipLevels = m_MipCount;
				srvDesc.Texture2DArray.ArraySize = desc.arraySize;
				if (isMS)
					srvDesc.Texture2DMSArray.ArraySize = desc.arraySize;
			}
			else if (isMS)
			{
				srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
			}
			else
			{
				srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
				srvDesc.Texture2D.MipLevels = m_MipCount;
			}

			if (m_SRV.ptr == D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN)
				m_SRV = DXCore::AllocateDescriptor(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
			pDevice->CreateShaderResourceView(m_pResource.Get(), &srvDesc, m_SRV);
		}

		if (HasAnyFlag(desc.usage, RHI::TextureUsage::RenderTarget))
		{
			D3D12_RENDER_TARGET_VIEW_DESC rtvDesc = {};
			rtvDesc.Format = m_ViewFormat;
			if (isArray || isCube)
			{
				rtvDesc.ViewDimension = isMS ? D3D12_RTV_DIMENSION_TEXTURE2DMSARRAY : D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
				rtvDesc.Texture2DArray.ArraySize = desc.arraySize;
				if (isMS)
					rtvDesc.Texture2DMSArray.ArraySize = desc.arraySize;
			}
			else
			{
				rtvDesc.ViewDimension = isMS ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D;
			}

			if (m_RTV.ptr == D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN)
				m_RTV = DXCore::AllocateDescriptor(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
			pDevice->CreateRenderTargetView(m_pResource.Get(), &rtvDesc, m_RTV);
		}

		if (isDepth)
		{
			D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
			dsvDesc.Format = GetDSVFormat(m_ViewFormat);
			dsvDesc.ViewDimension = isMS ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;

			if (m_DSV.ptr == D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN)
			{
				m_DSV = DXCore::AllocateDescriptor(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
				m_DSVReadOnly = DXCore::AllocateDescriptor(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
			}
			dsvDesc.Flags = D3D12_DSV_FLAG_NONE;
			pDevice->CreateDepthStencilView(m_pResource.Get(), &dsvDesc, m_DSV);
			dsvDesc.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH | (HasStencil(desc.format) ? D3D12_DSV_FLAG_READ_ONLY_STENCIL : D3D12_DSV_FLAG_NONE);
			pDevice->CreateDepthStencilView(m_pResource.Get(), &dsvDesc, m_DSVReadOnly);
		}

		if (HasAnyFlag(desc.usage, RHI::TextureUsage::UnorderedAccess))
		{
			// One UAV per mip, such that mips can be generated in a compute shader.
			for (uint32 mip = 0; mip < m_MipCount; ++mip)
			{
				D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
				uavDesc.Format = GetUAVFormat(m_ViewFormat);
				if (isArray || isCube)
				{
					uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
					uavDesc.Texture2DArray.MipSlice = mip;
					uavDesc.Texture2DArray.ArraySize = desc.arraySize;
				}
				else
				{
					uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
					uavDesc.Texture2D.MipSlice = mip;
				}

				if (m_UAVs[mip].ptr == D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN)
					m_UAVs[mip] = DXCore::AllocateDescriptor(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
				pDevice->CreateUnorderedAccessView(m_pResource.Get(), nullptr, &uavDesc, m_UAVs[mip]);
			}
		}
	}

	bool DXRHITexture::Init(const RHI::TextureData* pInitialData, uint32 initialDataCount)
	{
		if (!m_Resource.Init(m_Desc))
			return false;

		{
			const D3D12_RESOURCE_DESC resourceDesc = m_Resource.GetResource()->GetDesc();
			m_MemorySize = DXCore::GetDevice()->GetResourceAllocationInfo(0, 1, &resourceDesc).SizeInBytes;
		}

		if (pInitialData && initialDataCount > 0)
		{
			// Fill in pitches the caller left as 0 (tightly packed).
			std::vector<D3D12_SUBRESOURCE_DATA> subresources(initialDataCount);
			for (uint32 i = 0; i < initialDataCount; ++i)
			{
				const uint32 mip = i % m_Desc.mipLevels;
				const uint32 mipWidth = std::max(1u, m_Desc.width >> mip);
				const uint32 mipHeight = std::max(1u, m_Desc.height >> mip);
				const uint32 rows = IsCompressedFormat(m_Desc.format) ? std::max(1u, (mipHeight + 3) / 4) : mipHeight;

				const uint64 rowPitch = pInitialData[i].rowPitch != 0 ? pInitialData[i].rowPitch : GetFormatRowPitch(m_Desc.format, mipWidth);
				subresources[i].pData = pInitialData[i].pData;
				subresources[i].RowPitch = (LONG_PTR)rowPitch;
				subresources[i].SlicePitch = (LONG_PTR)(pInitialData[i].slicePitch != 0 ? pInitialData[i].slicePitch : rowPitch * rows);
			}

			DXCommandContext& context = DXCommandContext::Begin(L"Initialize Texture");
			const UINT64 uploadSize = GetRequiredIntermediateSize(m_Resource.GetResource(), 0, initialDataCount);
			DXDynAlloc mem = context.ReserveUploadMemory((size_t)uploadSize, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
			context.TransitionResource(m_Resource, D3D12_RESOURCE_STATE_COPY_DEST, true);
			const UINT64 copied = UpdateSubresources(context.GetCommandList(), m_Resource.GetResource(), mem.Buffer.GetResource(), mem.Offset, 0, initialDataCount, subresources.data());
			if (copied == 0)
				RS_LOG_ERROR("[DX12] UpdateSubresources failed for texture '{}'.", m_Desc.name);
			context.TransitionResource(m_Resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, true);
			context.Finish(true);
		}
		return true;
	}

	RHI::ResourceState DXRHITexture::GetCurrentState() const
	{
		return FromDXResourceState(m_Resource.GetUsageState());
	}

	// =================================================== Others ===================================================
	DXRHISampler::DXRHISampler(const RHI::SamplerDesc& desc)
		: RHI::Sampler(desc)
	{
		DXSamplerDesc samplerDesc = DXSamplerDesc::ToDXSamplerDesc(desc);
		m_Handle = samplerDesc.CreateDescriptor(); // Cached, identical samplers share a descriptor.
	}

	DXRHIQueryHeap::~DXRHIQueryHeap()
	{
		ComPtr<ID3D12Pageable> pPageable;
		if (m_pHeap && SUCCEEDED(m_pHeap.As(&pPageable)))
			DXCore::FreeObject(pPageable);
	}

	bool DXRHIQueryHeap::Init()
	{
		D3D12_QUERY_HEAP_DESC heapDesc = {};
		heapDesc.Type = ToDXQueryHeapType(m_Desc.type);
		heapDesc.Count = m_Desc.count;
		heapDesc.NodeMask = 1;
		HRESULT hr = DXCore::GetDevice()->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(&m_pHeap));
		if (FAILED(hr))
		{
			RS_LOG_ERROR("[DX12] CreateQueryHeap failed for '{}' (hr: 0x{:08X}).", m_Desc.name, (uint32)hr);
			return false;
		}
		m_pHeap->SetName(Utils::ToWString(m_Desc.name).c_str());
		return true;
	}

	bool DXRHICommandSignature::Init()
	{
		const uint32 count = (uint32)m_Desc.arguments.size();
		if (count == 0)
		{
			RS_LOG_ERROR("[DX12] Command signature '{}' has no arguments.", m_Desc.name);
			return false;
		}

		m_Signature.Reset(count);
		for (uint32 i = 0; i < count; ++i)
		{
			switch (m_Desc.arguments[i])
			{
			case RHI::Experimental::IndirectArgumentType::Draw:			m_Signature[i].Draw(); break;
			case RHI::Experimental::IndirectArgumentType::DrawIndexed:	m_Signature[i].DrawIndexed(); break;
			case RHI::Experimental::IndirectArgumentType::Dispatch:		m_Signature[i].Dispatch(); break;
			default:
				RS_LOG_ERROR("[DX12] Command signature '{}' has an unknown argument type {}.", m_Desc.name, (uint32)m_Desc.arguments[i]);
				return false;
			}
		}
		m_Signature.Finalize(nullptr);
		if (!m_Signature.GetSignature())
		{
			RS_LOG_ERROR("[DX12] Failed to create command signature '{}'.", m_Desc.name);
			return false;
		}
		return true;
	}

	// =================================================== Casts ===================================================
	// ====================================================== Views ======================================================
	std::unique_ptr<RHI::BufferView> DXRHIBuffer::CreateDefaultView(bool writable)
	{
		RHI::BufferViewDesc desc = RHI::Validation::GetDefaultBufferViewDesc(m_Desc, writable);
		if (!RHI::Validation::ResolveBufferViewDesc(m_Desc, desc))
			return nullptr;
		auto pView = std::make_unique<DXRHIBufferView>(*this, desc, nullptr);
		return pView->Init() ? std::move(pView) : nullptr;
	}

	std::unique_ptr<RHI::TextureView> DXRHITexture::CreateDefaultView(bool writable)
	{
		RHI::TextureViewDesc desc = RHI::Validation::GetDefaultTextureViewDesc(m_Desc, writable);
		if (!RHI::Validation::ResolveTextureViewDesc(m_Desc, desc))
			return nullptr;
		auto pView = std::make_unique<DXRHITextureView>(*this, desc, nullptr);
		return pView->Init() ? std::move(pView) : nullptr;
	}

	DXRHIBufferView::~DXRHIBufferView()
	{
		DXBindlessDescriptorHeap::FreePersistent(m_BindlessIndex);
	}

	bool DXRHIBufferView::Init()
	{
		ID3D12Resource* pResource = ToDX(*m_pBuffer).GetDXResource().GetResource();
		RS_ASSERT(pResource, "[DX12] Buffer '{}' has no resource.", m_pBuffer->GetName());

		const uint32 index = DXBindlessDescriptorHeap::AllocatePersistent();
		if (index == DXBindlessDescriptorHeap::InvalidIndex)
			return false;
		m_BindlessIndex = index;
		const D3D12_CPU_DESCRIPTOR_HANDLE handle = DXBindlessDescriptorHeap::GetHandle(index);

		if (m_Desc.type == RHI::BufferViewType::AccelerationStructure)
		{
			D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
			srvDesc.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
			srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srvDesc.RaytracingAccelerationStructure.Location = pResource->GetGPUVirtualAddress();
			DXCore::GetDevice()->CreateShaderResourceView(nullptr, &srvDesc, handle); // The resource is given by the address.
			return true;
		}

		DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
		uint32 stride = 0;
		bool raw = false;
		switch (m_Desc.type)
		{
		case RHI::BufferViewType::Structured:	stride = m_Desc.stride; break;
		case RHI::BufferViewType::Raw:			format = DXGI_FORMAT_R32_TYPELESS; raw = true; break;
		case RHI::BufferViewType::Typed:		format = ToDXFormat(m_Desc.format); break;
		}

		if (m_Desc.writable)
		{
			D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
			uavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
			uavDesc.Format = format;
			uavDesc.Buffer.FirstElement = m_Desc.firstElement;
			uavDesc.Buffer.NumElements = (UINT)m_Desc.elementCount;
			uavDesc.Buffer.StructureByteStride = stride;
			uavDesc.Buffer.Flags = raw ? D3D12_BUFFER_UAV_FLAG_RAW : D3D12_BUFFER_UAV_FLAG_NONE;
			DXCore::GetDevice()->CreateUnorderedAccessView(pResource, nullptr, &uavDesc, handle);
		}
		else
		{
			D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
			srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
			srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srvDesc.Format = format;
			srvDesc.Buffer.FirstElement = m_Desc.firstElement;
			srvDesc.Buffer.NumElements = (UINT)m_Desc.elementCount;
			srvDesc.Buffer.StructureByteStride = stride;
			srvDesc.Buffer.Flags = raw ? D3D12_BUFFER_SRV_FLAG_RAW : D3D12_BUFFER_SRV_FLAG_NONE;
			DXCore::GetDevice()->CreateShaderResourceView(pResource, &srvDesc, handle);
		}
		return true;
	}

	DXRHITextureView::~DXRHITextureView()
	{
		DXBindlessDescriptorHeap::FreePersistent(m_BindlessIndex);
	}

	bool DXRHITextureView::Init()
	{
		DXRHITextureResource& resource = ToDX(*m_pTexture).GetDXResource();
		ID3D12Resource* pResource = resource.GetResource();
		RS_ASSERT(pResource, "[DX12] Texture '{}' has no resource.", m_pTexture->GetName());

		const RHI::TextureDesc& texDesc = m_pTexture->GetDesc();
		const bool isMS = texDesc.sampleCount > 1;
		const bool isCube = texDesc.dimension == RHI::TextureDimension::TextureCube;
		const bool isArray = texDesc.dimension == RHI::TextureDimension::Texture2DArray || isCube;
		const bool isDepth = HasAnyFlag(texDesc.usage, RHI::TextureUsage::DepthStencil);

		DXGI_FORMAT format = ToDXFormat(m_Desc.format);
		if (format == DXGI_FORMAT_UNKNOWN)
		{
			RS_LOG_ERROR("[DX12] View of texture '{}': format {} has no DXGI equivalent.", m_pTexture->GetName(), RS::ToString(m_Desc.format));
			return false;
		}
		if (isDepth)
			format = DXPixelBuffer::GetDepthFormat(format);
		else if (m_Desc.writable)
			format = DXPixelBuffer::GetUAVFormat(format);

		const uint32 index = DXBindlessDescriptorHeap::AllocatePersistent();
		if (index == DXBindlessDescriptorHeap::InvalidIndex)
			return false;
		m_BindlessIndex = index;
		const D3D12_CPU_DESCRIPTOR_HANDLE handle = DXBindlessDescriptorHeap::GetHandle(index);

		if (m_Desc.writable)
		{
			D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
			uavDesc.Format = format;
			if (isArray)
			{
				uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
				uavDesc.Texture2DArray.MipSlice = m_Desc.firstMip;
				uavDesc.Texture2DArray.FirstArraySlice = m_Desc.firstSlice;
				uavDesc.Texture2DArray.ArraySize = m_Desc.sliceCount;
			}
			else
			{
				uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
				uavDesc.Texture2D.MipSlice = m_Desc.firstMip;
			}
			DXCore::GetDevice()->CreateUnorderedAccessView(pResource, nullptr, &uavDesc, handle);
			return true;
		}

		D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
		srvDesc.Format = format;
		srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		const bool wholeCube = isCube && m_Desc.firstSlice == 0 && m_Desc.sliceCount == 6;
		if (wholeCube)
		{
			srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
			srvDesc.TextureCube.MostDetailedMip = m_Desc.firstMip;
			srvDesc.TextureCube.MipLevels = m_Desc.mipCount;
		}
		else if (isArray && isMS)
		{
			srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY;
			srvDesc.Texture2DMSArray.FirstArraySlice = m_Desc.firstSlice;
			srvDesc.Texture2DMSArray.ArraySize = m_Desc.sliceCount;
		}
		else if (isArray)
		{
			srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
			srvDesc.Texture2DArray.MostDetailedMip = m_Desc.firstMip;
			srvDesc.Texture2DArray.MipLevels = m_Desc.mipCount;
			srvDesc.Texture2DArray.FirstArraySlice = m_Desc.firstSlice;
			srvDesc.Texture2DArray.ArraySize = m_Desc.sliceCount;
		}
		else if (isMS)
		{
			srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
		}
		else
		{
			srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			srvDesc.Texture2D.MostDetailedMip = m_Desc.firstMip;
			srvDesc.Texture2D.MipLevels = m_Desc.mipCount;
		}
		DXCore::GetDevice()->CreateShaderResourceView(pResource, &srvDesc, handle);
		return true;
	}

	bool DXRHINullViews::Create(bool raytracing)
	{
		ID3D12Device* pDevice = DXCore::GetDevice();
		for (uint32 kind = 0; kind < Count; ++kind)
		{
			const uint32 index = DXBindlessDescriptorHeap::AllocatePersistent();
			if (index == DXBindlessDescriptorHeap::InvalidIndex)
				return false;
			s_Indices[kind] = index;
			const D3D12_CPU_DESCRIPTOR_HANDLE handle = DXBindlessDescriptorHeap::GetHandle(index);

			switch ((RHI::ShaderBindingKind)kind)
			{
			case RHI::ShaderBindingKind::Buffer:
			{
				D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
				desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
				desc.Format = DXGI_FORMAT_R32_TYPELESS;
				desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
				desc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
				pDevice->CreateShaderResourceView(nullptr, &desc, handle);
				break;
			}
			case RHI::ShaderBindingKind::RWBuffer:
			{
				D3D12_UNORDERED_ACCESS_VIEW_DESC desc = {};
				desc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
				desc.Format = DXGI_FORMAT_R32_TYPELESS;
				desc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
				pDevice->CreateUnorderedAccessView(nullptr, nullptr, &desc, handle);
				break;
			}
			case RHI::ShaderBindingKind::AccelerationStructure:
			{
				// An empty scene: every ray misses. Without ray tracing support, a buffer: such shaders never trace.
				if (raytracing)
				{
					if (!CreateEmptyScene(handle))
						return false;
					break;
				}
				D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
				desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
				desc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
				desc.Format = DXGI_FORMAT_R32_TYPELESS;
				desc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
				pDevice->CreateShaderResourceView(nullptr, &desc, handle);
				break;
			}
			case RHI::ShaderBindingKind::Texture:
			{
				D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
				desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
				desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
				desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
				desc.Texture2D.MipLevels = 1;
				pDevice->CreateShaderResourceView(nullptr, &desc, handle);
				break;
			}
			default:
			{
				D3D12_UNORDERED_ACCESS_VIEW_DESC desc = {};
				desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
				desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
				pDevice->CreateUnorderedAccessView(nullptr, nullptr, &desc, handle);
				break;
			}
			}
		}
		return true;
	}

	bool DXRHINullViews::CreateEmptyScene(D3D12_CPU_DESCRIPTOR_HANDLE handle)
	{
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
		inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
		inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		inputs.NumDescs = 0;
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info = {};
		DXCore::GetDevice()->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);

		s_pEmptyScene = std::make_unique<DXRHIBufferResource>();
		DXRHIBufferResource scratch;
		if (!s_pEmptyScene->Init(RHI::BufferDesc::AccelerationStructure("Empty Scene", std::max<uint64>(info.ResultDataMaxSizeInBytes, 256)), nullptr)
			|| !scratch.Init(RHI::BufferDesc::RawBuffer("Empty Scene Scratch", std::max<uint64>(info.ScratchDataSizeInBytes, 256), true), nullptr))
		{
			RS_LOG_ERROR("[DX12] Failed to create the empty acceleration structure.");
			return false;
		}

		DXCommandContext& context = DXCommandContext::Begin(L"Build Empty Scene");
		context.TransitionResource(scratch, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
		Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> pList;
		if (FAILED(context.GetCommandList()->QueryInterface(IID_PPV_ARGS(&pList))))
		{
			context.Finish(true);
			RS_LOG_ERROR("[DX12] The command list has no ID3D12GraphicsCommandList4 interface.");
			return false;
		}
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build = {};
		build.Inputs = inputs;
		build.DestAccelerationStructureData = s_pEmptyScene->GetGpuVirtualAddress();
		build.ScratchAccelerationStructureData = scratch.GetGpuVirtualAddress();
		pList->BuildRaytracingAccelerationStructure(&build, 0, nullptr);
		context.InsertUAVBarrier(*s_pEmptyScene, true);
		context.Finish(true); // The scratch buffer is released when this returns.

		D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
		desc.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
		desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		desc.RaytracingAccelerationStructure.Location = s_pEmptyScene->GetGpuVirtualAddress();
		DXCore::GetDevice()->CreateShaderResourceView(nullptr, &desc, handle);
		return true;
	}

	void DXRHINullViews::Destroy()
	{
		s_pEmptyScene.reset();
		for (uint32& index : s_Indices)
		{
			DXBindlessDescriptorHeap::FreePersistent(index);
			index = RHI::InvalidBindlessIndex;
		}
	}

	uint32 DXRHINullViews::GetIndex(RHI::ShaderBindingKind kind)
	{
		RS_ASSERT(RHI::IsResource(kind), "[DX12] Only resources have null views.");
		return s_Indices[(uint32)kind];
	}

	DXRHIBuffer& ToDX(RHI::Buffer& buffer)
	{
		DXRHIBuffer* pBuffer = dynamic_cast<DXRHIBuffer*>(&buffer);
		RS_ASSERT(pBuffer != nullptr, "[DX12] Buffer '{}' was not created by the DX12 backend!", buffer.GetName());
		return *pBuffer;
	}

	DXRHITexture& ToDX(RHI::Texture& texture)
	{
		DXRHITexture* pTexture = dynamic_cast<DXRHITexture*>(&texture);
		RS_ASSERT(pTexture != nullptr, "[DX12] Texture '{}' was not created by the DX12 backend!", texture.GetName());
		return *pTexture;
	}

	DXGPUResource& ToDXResource(RHI::Resource& resource)
	{
		if (resource.GetResourceType() == RHI::ResourceType::Buffer)
			return ToDX(static_cast<RHI::Buffer&>(resource)).GetDXResource();
		return ToDX(static_cast<RHI::Texture&>(resource)).GetDXResource();
	}
}
