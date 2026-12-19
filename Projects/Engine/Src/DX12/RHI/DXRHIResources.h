#pragma once

#include "Graphics/RHI/RHIResources.h"
#include "Graphics/RHI/RHIExperimental.h"

#include "DX12/Final/DXGPUBuffers.h"
#include "DX12/Final/DXPixelBuffer.h"
#include "DX12/Final/DXCommandSignature.h"

namespace RS::DX12
{
	// ---------------------------------------------------- Buffer ----------------------------------------------------
	// A D3D12 buffer created from an RHI description. Derives from DXGPUBuffer so it works with the MiniEngine contexts.
	class DXRHIBufferResource : public DXGPUBuffer
	{
	public:
		DXRHIBufferResource() = default;
		~DXRHIBufferResource() override { Destroy(); }

		bool Init(const RHI::BufferDesc& desc, const void* pInitialData);

		bool HasSRV() const { return m_SRV.ptr != D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN; }
		bool HasUAV() const { return m_UAV.ptr != D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN; }
		const D3D12_CPU_DESCRIPTOR_HANDLE& GetUAVHandle() const { return m_UAV; }
		D3D12_HEAP_TYPE GetHeapType() const { return m_HeapType; }

	protected:
		void CreateDerivedViews() override;

	private:
		RHI::BufferDesc m_Desc;
		D3D12_HEAP_TYPE m_HeapType = D3D12_HEAP_TYPE_DEFAULT;
	};

	class DXRHIBuffer : public RHI::Buffer
	{
	public:
		explicit DXRHIBuffer(const RHI::BufferDesc& desc) : RHI::Buffer(desc) {}
		~DXRHIBuffer() override;

		bool Init(const void* pInitialData) { return m_Resource.Init(m_Desc, pInitialData); }

		void* Map() override;
		void Unmap() override;

		RHI::ResourceState GetCurrentState() const override;
		void* GetNativeResource() const override { return (void*)m_Resource.GetResource(); }

		DXRHIBufferResource& GetDXResource() { return m_Resource; }

	private:
		DXRHIBufferResource m_Resource;
		void* m_pMappedData = nullptr;
	};

	// ---------------------------------------------------- Texture ----------------------------------------------------
	// A D3D12 texture created from an RHI description, with the views its usage needs.
	class DXRHITextureResource : public DXPixelBuffer
	{
	public:
		static constexpr uint32 MaxMips = 16;

		DXRHITextureResource();
		~DXRHITextureResource() { Destroy(); }

		bool Init(const RHI::TextureDesc& desc);

		const D3D12_CPU_DESCRIPTOR_HANDLE& GetSRV() const { return m_SRV; }
		const D3D12_CPU_DESCRIPTOR_HANDLE& GetRTV() const { return m_RTV; }
		const D3D12_CPU_DESCRIPTOR_HANDLE& GetDSV(bool readOnly = false) const { return readOnly ? m_DSVReadOnly : m_DSV; }
		const D3D12_CPU_DESCRIPTOR_HANDLE& GetUAV(uint32 mip = 0) const { return m_UAVs[mip]; }
		const D3D12_CPU_DESCRIPTOR_HANDLE* GetUAVs() const { return m_UAVs; }

		bool HasSRV() const { return m_SRV.ptr != D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN; }
		bool HasRTV() const { return m_RTV.ptr != D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN; }
		bool HasDSV() const { return m_DSV.ptr != D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN; }
		bool HasUAV() const { return m_UAVs[0].ptr != D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN; }

		DXGI_FORMAT GetViewFormat() const { return m_ViewFormat; }
		uint32 GetMipCount() const { return m_MipCount; }
		uint32 GetSubresourceCount() const { return m_MipCount * m_ArraySize; }

	private:
		void CreateViews(const RHI::TextureDesc& desc);

		DXGI_FORMAT m_ViewFormat = DXGI_FORMAT_UNKNOWN;
		uint32 m_MipCount = 1;
		D3D12_CPU_DESCRIPTOR_HANDLE m_SRV;
		D3D12_CPU_DESCRIPTOR_HANDLE m_RTV;
		D3D12_CPU_DESCRIPTOR_HANDLE m_DSV;
		D3D12_CPU_DESCRIPTOR_HANDLE m_DSVReadOnly;
		D3D12_CPU_DESCRIPTOR_HANDLE m_UAVs[MaxMips];
	};

	class DXRHITexture : public RHI::Texture
	{
	public:
		explicit DXRHITexture(const RHI::TextureDesc& desc) : RHI::Texture(desc) {}

		bool Init(const RHI::TextureData* pInitialData, uint32 initialDataCount);

		RHI::ResourceState GetCurrentState() const override;
		uint64 GetMemorySize() const override { return m_MemorySize; }
		void* GetNativeResource() const override { return (void*)m_Resource.GetResource(); }

		DXRHITextureResource& GetDXResource() { return m_Resource; }

	private:
		DXRHITextureResource m_Resource;
		uint64 m_MemorySize = 0;
	};

	// ---------------------------------------------------- Others ----------------------------------------------------
	class DXRHISampler : public RHI::Sampler
	{
	public:
		explicit DXRHISampler(const RHI::SamplerDesc& desc);
		D3D12_CPU_DESCRIPTOR_HANDLE GetHandle() const { return m_Handle; }
	private:
		D3D12_CPU_DESCRIPTOR_HANDLE m_Handle;
	};

	class DXRHIQueryHeap : public RHI::QueryHeap
	{
	public:
		explicit DXRHIQueryHeap(const RHI::QueryHeapDesc& desc) : RHI::QueryHeap(desc) {}
		~DXRHIQueryHeap() override;
		bool Init();
		ID3D12QueryHeap* GetHeap() const { return m_pHeap.Get(); }
	private:
		Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_pHeap;
	};

	class DXRHICommandSignature : public RHI::Experimental::CommandSignature
	{
	public:
		explicit DXRHICommandSignature(const RHI::Experimental::CommandSignatureDesc& desc) : RHI::Experimental::CommandSignature(desc) {}
		bool Init();
		DXCommandSignature& GetSignature() { return m_Signature; }
	private:
		DXCommandSignature m_Signature;
	};

	// Helpers to get the backend object behind an RHI interface. Assert if the object is not from this backend.
	DXRHIBuffer& ToDX(RHI::Buffer& buffer);
	DXRHITexture& ToDX(RHI::Texture& texture);
	DXGPUResource& ToDXResource(RHI::Resource& resource);
}
