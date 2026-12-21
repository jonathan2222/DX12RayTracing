//
// Copyright (c) Microsoft. All rights reserved.
// This code is licensed under the MIT License (MIT).
// THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
// IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
// PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
//
// Developed by Minigraph
//
// Author:  James Stanard
//
// Modified by: Jonathan Åleskog

#pragma once

#include <array>
#include <string>
#include <vector>
#include <queue>
#include <mutex>
#include <stdint.h>
#include <atomic>
#include <span>
#include "DX12/Final/DXCommandAllocatorPool.h"
#include "Graphics/RHI/RHITypes.h"

#include "Core/FileWatcher.h" // Shader hot-reloading

namespace RS::DX12
{
    // The RHI queue a D3D12 list type submits to. Its value is stored in the top bits of the queue's fence values
    // (RHI::MakeFenceValue), so a fence value says which queue signals it.
    inline RHI::QueueType ToRHIQueueType(D3D12_COMMAND_LIST_TYPE type)
    {
        switch (type)
        {
        case D3D12_COMMAND_LIST_TYPE_COMPUTE: return RHI::QueueType::Compute;
        case D3D12_COMMAND_LIST_TYPE_COPY: return RHI::QueueType::Copy;
        default: return RHI::QueueType::Graphics;
        }
    }

    /*
        A D3D12 command queue and its fence. Thread safe: lists can be submitted and fences checked or waited on from
        any thread. Fence values are RHI fence values (see RHI::MakeFenceValue in RHITypes.h).
    */
    class DXCommandQueue
    {
        friend class DXCommandListManager;
        friend class DXCommandContext;

    public:
        DXCommandQueue(D3D12_COMMAND_LIST_TYPE Type);
        ~DXCommandQueue();

        void Create(ID3D12Device* pDevice);
        void Shutdown();

        inline bool IsReady()
        {
            return m_CommandQueue != nullptr;
        }

        uint64_t IncrementFence(void);
        bool IsFenceComplete(uint64_t FenceValue);
        // The GPU queue waits until FenceValue (of any queue) is reached. Work submitted after this runs after the wait.
        void StallForFence(uint64_t FenceValue);
        void StallForProducer(DXCommandQueue& Producer);
        // The CPU waits until FenceValue (of this queue) is reached.
        void WaitForFence(uint64_t FenceValue);
        void WaitForIdle(void) { WaitForFence(IncrementFence()); }

        ID3D12CommandQueue* GetCommandQueue() { return m_CommandQueue; }
        D3D12_COMMAND_LIST_TYPE GetType() const { return m_Type; }

        // The value the next submission signals. Values below it are submitted (but maybe not complete).
        uint64_t GetNextFenceValue() const { return m_NextFenceValue.load(std::memory_order_acquire); }

        // Adds the names of the last submissions that were not seen to finish, for the report of a lost device.
        void AppendUnfinishedSubmissions(std::string& Text);

    private:

        // Makes this queue wait for the fences in Waits (skipping its own, complete and unsubmitted ones), then
        // executes the list and signals. The waits and the execution are one atomic step for this queue.
        // Name (the context's) is for the report of a lost device.
        uint64_t ExecuteCommandList(ID3D12CommandList* List, std::span<const uint64_t> Waits, const std::wstring& Name);
        // Called with m_FenceMutex held.
        void StallForFenceLocked(uint64_t FenceValue);
        ID3D12CommandAllocator* RequestAllocator(void);
        void DiscardAllocator(uint64_t FenceValueForReset, ID3D12CommandAllocator* Allocator);

        ID3D12CommandQueue* m_CommandQueue;

        const D3D12_COMMAND_LIST_TYPE m_Type;

        DXCommandAllocatorPool m_AllocatorPool;
        std::mutex m_FenceMutex; // Orders Wait, ExecuteCommandLists and Signal calls on the queue.

        // Lifetime of these objects is managed by the descriptor cache
        ID3D12Fence* m_pFence;
        std::atomic<uint64_t> m_NextFenceValue;          // Written under m_FenceMutex.
        std::atomic<uint64_t> m_LastCompletedFenceValue; // Only grows. A cache of m_pFence->GetCompletedValue().

        struct Submission
        {
            uint64_t FenceValue = 0;
            std::wstring Name;
        };
        std::mutex m_SubmissionMutex;
        std::array<Submission, 16> m_Submissions; // The last ones, a ring indexed by fence value.

    };

    class DXCommandListManager
    {
    public:
        DXCommandListManager();
        ~DXCommandListManager();

        void Create(ID3D12Device* pDevice);
        void Shutdown();

        DXCommandQueue& GetGraphicsQueue(void) { return m_GraphicsQueue; }
        DXCommandQueue& GetComputeQueue(void) { return m_ComputeQueue; }
        DXCommandQueue& GetCopyQueue(void) { return m_CopyQueue; }

        DXCommandQueue& GetQueue(D3D12_COMMAND_LIST_TYPE Type = D3D12_COMMAND_LIST_TYPE_DIRECT)
        {
            switch (Type)
            {
            case D3D12_COMMAND_LIST_TYPE_COMPUTE: return m_ComputeQueue;
            case D3D12_COMMAND_LIST_TYPE_COPY: return m_CopyQueue;
            default: return m_GraphicsQueue;
            }
        }

        ID3D12CommandQueue* GetCommandQueue()
        {
            return m_GraphicsQueue.GetCommandQueue();
        }

        void CreateNewCommandList(
            D3D12_COMMAND_LIST_TYPE Type,
            ID3D12GraphicsCommandList** List,
            ID3D12CommandAllocator** Allocator);

        // The queue that signals FenceValue (from the queue type in its top bits).
        DXCommandQueue& GetQueueForFence(uint64_t FenceValue)
        {
            switch (RHI::GetFenceQueue(FenceValue))
            {
            case RHI::QueueType::Compute: return m_ComputeQueue;
            case RHI::QueueType::Copy: return m_CopyQueue;
            default: return m_GraphicsQueue;
            }
        }

        // Test to see if a fence has already been reached
        bool IsFenceComplete(uint64_t FenceValue)
        {
            return GetQueueForFence(FenceValue).IsFenceComplete(FenceValue);
        }

        // The CPU will wait for a fence to reach a specified value
        void WaitForFence(uint64_t FenceValue);

        void AppendUnfinishedSubmissions(std::string& Text)
        {
            m_GraphicsQueue.AppendUnfinishedSubmissions(Text);
            m_ComputeQueue.AppendUnfinishedSubmissions(Text);
            m_CopyQueue.AppendUnfinishedSubmissions(Text);
        }

        // The CPU will wait for all command queues to empty (so that the GPU is idle)
        void IdleGPU(void)
        {
            m_GraphicsQueue.WaitForIdle();
            m_ComputeQueue.WaitForIdle();
            m_CopyQueue.WaitForIdle();
        }

    private:

        ID3D12Device* m_pDevice;

        DXCommandQueue m_GraphicsQueue;
        DXCommandQueue m_ComputeQueue;
        DXCommandQueue m_CopyQueue;
    };
}
