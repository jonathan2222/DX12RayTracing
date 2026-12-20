#include "PreCompiled.h"
#include "DXBindlessDescriptorHeap.h"

#include "DX12/Final/DXCore.h"
#include "DX12/Final/DXCommandListManager.h"

namespace RS::DX12
{
	bool DXBindlessDescriptorHeap::Create()
	{
		RS_ASSERT(!s_pHeap, "[DX12] The bindless descriptor heap is already created.");

		D3D12_DESCRIPTOR_HEAP_DESC desc = {};
		desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		desc.NumDescriptors = TotalCount;
		desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		desc.NodeMask = 1;
		const HRESULT hr = DXCore::GetDevice()->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&s_pHeap));
		if (FAILED(hr))
		{
			RS_LOG_CRITICAL("[DX12] Failed to create the bindless descriptor heap with {} descriptors (HRESULT {:#10x}).", TotalCount, (uint32)hr);
			return false;
		}
		s_pHeap->SetName(L"Bindless Descriptor Heap");

		s_DescriptorSize = DXCore::GetDevice()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		s_FirstHandle = DXDescriptorHandle(s_pHeap->GetCPUDescriptorHandleForHeapStart(), s_pHeap->GetGPUDescriptorHandleForHeapStart());
		return true;
	}

	void DXBindlessDescriptorHeap::Destroy()
	{
		{
			std::lock_guard<std::mutex> lock(s_PersistentMutex);
			if (s_PersistentUsed > 0)
				RS_LOG_WARNING("[DX12] {} bindless descriptors are still in use when the heap is destroyed (views were leaked).", s_PersistentUsed);
			s_FreePersistent.clear();
			s_NextPersistent = 0;
			s_PersistentUsed = 0;
		}
		{
			std::lock_guard<std::mutex> lock(s_PageMutex);
			s_RetiredPages = {};
			s_AvailablePages = {};
			s_NextPage = 0;
		}
		s_pHeap = nullptr;
	}

	DXDescriptorHandle DXBindlessDescriptorHeap::GetHandle(uint32 index)
	{
		RS_ASSERT(index < TotalCount, "[DX12] Bindless descriptor index {} is out of range.", index);
		return s_FirstHandle + (INT)(index * s_DescriptorSize);
	}

	uint32 DXBindlessDescriptorHeap::AllocatePersistent()
	{
		std::lock_guard<std::mutex> lock(s_PersistentMutex);
		uint32 index = InvalidIndex;
		if (!s_FreePersistent.empty())
		{
			index = s_FreePersistent.back();
			s_FreePersistent.pop_back();
		}
		else if (s_NextPersistent < PersistentCount)
		{
			index = s_NextPersistent++;
		}
		else
		{
			RS_LOG_ERROR("[DX12] The bindless descriptor heap is full ({} views). Release views or raise PersistentCount.", PersistentCount);
			return InvalidIndex;
		}
		s_PersistentUsed++;
		return index;
	}

	void DXBindlessDescriptorHeap::FreePersistent(uint32 index)
	{
		if (index == InvalidIndex)
			return;
		RS_ASSERT(index < PersistentCount, "[DX12] FreePersistent: {} is not a persistent bindless index.", index);

		DXCore::DeferCall([index]()
			{
				std::lock_guard<std::mutex> lock(s_PersistentMutex);
				if (!s_pHeap)
					return; // Destroyed: everything is free already.
				s_FreePersistent.push_back(index);
				s_PersistentUsed--;
			});
	}

	uint32 DXBindlessDescriptorHeap::GetPersistentUsedCount()
	{
		std::lock_guard<std::mutex> lock(s_PersistentMutex);
		return s_PersistentUsed;
	}

	uint32 DXBindlessDescriptorHeap::RequestPage()
	{
		std::lock_guard<std::mutex> lock(s_PageMutex);
		DXCommandListManager* pManager = DXCore::GetCommandListManager();

		while (!s_RetiredPages.empty() && pManager->IsFenceComplete(s_RetiredPages.front().first))
		{
			s_AvailablePages.push(s_RetiredPages.front().second);
			s_RetiredPages.pop();
		}

		if (s_AvailablePages.empty())
		{
			if (s_NextPage < DynamicPageCount)
				return s_NextPage++;

			// Every page is in use. Wait for the oldest one the GPU is still reading.
			RS_ASSERT(!s_RetiredPages.empty(), "[DX12] All {} dynamic descriptor pages are held by open command contexts.", DynamicPageCount);
			static bool s_HasWarned = false;
			if (!s_HasWarned)
			{
				RS_LOG_WARNING("[DX12] Ran out of dynamic descriptor pages, waiting for the GPU. Raise DXBindlessDescriptorHeap::DynamicPageCount.");
				s_HasWarned = true;
			}
			pManager->WaitForFence(s_RetiredPages.front().first);
			s_AvailablePages.push(s_RetiredPages.front().second);
			s_RetiredPages.pop();
		}

		const uint32 page = s_AvailablePages.front();
		s_AvailablePages.pop();
		return page;
	}

	void DXBindlessDescriptorHeap::RetirePages(uint64 fenceValue, const std::vector<uint32>& pages)
	{
		std::lock_guard<std::mutex> lock(s_PageMutex);
		for (uint32 page : pages)
			s_RetiredPages.push({ fenceValue, page });
	}
}
