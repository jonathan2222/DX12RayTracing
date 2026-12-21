#pragma once

#include "DX12/Final/DXDevice.h"
#include "DX12/Final/DXCommandListManager.h"
#include "DX12/Final/DXDescriptorHeap.h" // DXDescriptorAllocator

#include <mutex>
#include <functional>
#include <vector>

namespace RS::DX12
{
	class DXDisplay;
	class DXContextManager;

	class DXCore
	{
	public:
		struct InitDesc
		{
			HWND hWnd = nullptr;			// nullptr = headless, no swap chain is created.
			uint32 width = 0;
			uint32 height = 0;
			DXGI_FORMAT swapChainFormat = DXGI_FORMAT_R10G10B10A2_UNORM;
			bool vsync = true;
			bool enableDebugLayer = false;
			bool enableGPUValidation = false;
			bool breakOnError = false;
			bool enableGPUCrashInfo = false;
		};

	public:
		// Returns false and logs the reason on failure. Call Destroy even if Init failed.
		static bool Init(const InitDesc& desc);
		static void Destroy();
		static bool IsInitialized() { return m_spContextManager != nullptr; }

		// nullptr when running headless.
		static DXDisplay* GetDXDisplay() { return m_spDisplay; }

		static DX12_DEVICE_TYPE* GetDevice() { return m_sDevice.GetD3D12Device(); }
		static DXDevice* GetDXDevice() { return &m_sDevice; }
		static DXContextManager* GetContextManager() { return m_spContextManager; }
		static DXCommandListManager* GetCommandListManager() { return &m_sCommandListManager; }

		inline static D3D12_CPU_DESCRIPTOR_HANDLE AllocateDescriptor(D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count = 1)
		{
			return m_sDescriptorAllocator[type].Allocate(count);
		}

		// Keeps the resource alive until the GPU has finished all work submitted before this call
		// (and the graphics work recorded right now). Then it is released.
		static void FreeResource(Microsoft::WRL::ComPtr<ID3D12Resource> pResource);
		// Same as above for any D3D12 object (pipelines, query heaps...).
		static void FreeObject(Microsoft::WRL::ComPtr<ID3D12Pageable> pObject);
		// Calls 'callback' once the GPU has finished the same work FreeResource waits for. Used to free descriptors.
		// If the core is not initialized the callback is called right away.
		static void DeferCall(std::function<void()> callback);
		// Releases the resources the GPU is done with. Called once per frame and after waiting for the GPU.
		static void ProcessDeferredReleases();

		// Waits for all queues to finish and releases all pending resources.
		static void IdleGPU();

	private:
		struct PendingRelease
		{
			Microsoft::WRL::ComPtr<ID3D12Pageable> pObject;
			std::function<void()> callback;
			uint64 graphicsFence;
			uint64 computeFence;
			uint64 copyFence;
		};

		inline static DXDevice m_sDevice;
		inline static DXCommandListManager m_sCommandListManager;
		inline static DXContextManager* m_spContextManager = nullptr;
		inline static DXDisplay* m_spDisplay = nullptr;
		inline static std::mutex m_sPendingReleasesMutex;
		inline static std::vector<PendingRelease> m_sPendingReleases;

		static PendingRelease MakePendingRelease();
		static void ReleaseAllPending(); // Lock m_sPendingReleasesMutex first.

		inline static DXDescriptorAllocator m_sDescriptorAllocator[D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES] =
		{
			D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
			D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER,
			D3D12_DESCRIPTOR_HEAP_TYPE_RTV,
			D3D12_DESCRIPTOR_HEAP_TYPE_DSV
		};
	};
}
