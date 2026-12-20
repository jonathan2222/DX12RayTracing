#pragma once

#include "DX12/Final/DXDescriptorHeap.h"

#include <mutex>
#include <queue>
#include <vector>

namespace RS::DX12
{
	/*
		The one shader visible CBV/SRV/UAV descriptor heap. It is bound on every graphics and compute command list, so
		shaders can read any view through ResourceDescriptorHeap[index] (bindless, Shader Model 6.6).

		The heap has two regions:
		- Persistent: one slot per RHI view (BufferView, TextureView). The slot index is the bindless index the shader
		  uses. Slots are freed when the GPU is done with them (DXCore::DeferCall).
		- Dynamic: pages of DynamicPageSize descriptors used by DXDynamicDescriptorHeap to build the descriptor tables of
		  the classic binding layouts. A page is reused once the command list that used it has finished on the GPU.

		Having a single heap means the heap never has to be switched in the middle of a command list.
	*/
	class DXBindlessDescriptorHeap
	{
	public:
		static constexpr uint32 InvalidIndex = 0xFFFFFFFF;
		static constexpr uint32 PersistentCount = 65536;
		static constexpr uint32 DynamicPageSize = 1024;
		static constexpr uint32 DynamicPageCount = 256;
		static constexpr uint32 TotalCount = PersistentCount + DynamicPageSize * DynamicPageCount;

		static bool Create();
		static void Destroy();
		static bool IsCreated() { return s_pHeap != nullptr; }

		static ID3D12DescriptorHeap* GetHeap() { return s_pHeap.Get(); }
		static uint32 GetDescriptorSize() { return s_DescriptorSize; }
		static DXDescriptorHandle GetHandle(uint32 index);

		// Persistent slots. Allocate returns InvalidIndex (and logs an error) when the region is full.
		static uint32 AllocatePersistent();
		// Frees the slot once the GPU is done with the work recorded so far.
		static void FreePersistent(uint32 index);
		static uint32 GetPersistentUsedCount();

		// Dynamic pages, used by DXDynamicDescriptorHeap. RequestPage waits for the GPU if every page is in use.
		static uint32 RequestPage();
		static void RetirePages(uint64 fenceValue, const std::vector<uint32>& pages);
		static DXDescriptorHandle GetPageStart(uint32 page) { return GetHandle(PersistentCount + page * DynamicPageSize); }

	private:
		inline static Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> s_pHeap;
		inline static uint32 s_DescriptorSize = 0;
		inline static DXDescriptorHandle s_FirstHandle;

		inline static std::mutex s_PersistentMutex;
		inline static std::vector<uint32> s_FreePersistent;		// Freed slots, reused first.
		inline static uint32 s_NextPersistent = 0;				// Slots at and after this were never used.
		inline static uint32 s_PersistentUsed = 0;

		inline static std::mutex s_PageMutex;
		inline static std::queue<std::pair<uint64, uint32>> s_RetiredPages; // (fence value, page)
		inline static std::queue<uint32> s_AvailablePages;
		inline static uint32 s_NextPage = 0;
	};
}
