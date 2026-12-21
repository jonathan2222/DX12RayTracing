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

#include "PreCompiled.h"
#include "DXCommandListManager.h"

#include "DX12/Final/DXCore.h"

RS::DX12::DXCommandQueue::DXCommandQueue(D3D12_COMMAND_LIST_TYPE type) :
    m_Type(type),
    m_CommandQueue(nullptr),
    m_pFence(nullptr),
    m_NextFenceValue(RHI::MakeFenceValue(ToRHIQueueType(type), 1)),
    m_LastCompletedFenceValue(RHI::MakeFenceValue(ToRHIQueueType(type), 0)),
    m_AllocatorPool(type)
{
}

RS::DX12::DXCommandQueue::~DXCommandQueue()
{
    Shutdown();
}

void RS::DX12::DXCommandQueue::Create(ID3D12Device* pDevice)
{
    RS_ASSERT(pDevice != nullptr);
    RS_ASSERT(!IsReady());
    RS_ASSERT(m_AllocatorPool.Size() == 0);

    D3D12_COMMAND_QUEUE_DESC QueueDesc = {};
    QueueDesc.Type = m_Type;
    QueueDesc.NodeMask = 1;
    pDevice->CreateCommandQueue(&QueueDesc, IID_PPV_ARGS(&m_CommandQueue));
    m_CommandQueue->SetName(L"CommandListManager::m_CommandQueue");

    DXCall(pDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_pFence)));
    m_pFence->SetName(L"CommandListManager::m_pFence");
    m_pFence->Signal(RHI::MakeFenceValue(ToRHIQueueType(m_Type), 0));

    const wchar_t* pQueueName = m_Type == D3D12_COMMAND_LIST_TYPE_COMPUTE ? L"Compute Queue" : m_Type == D3D12_COMMAND_LIST_TYPE_COPY ? L"Copy Queue" : L"Graphics Queue";
    m_CommandQueue->SetName(pQueueName);

    m_AllocatorPool.Create(pDevice);

    RS_ASSERT(IsReady());
}

void RS::DX12::DXCommandQueue::Shutdown()
{
    if (m_CommandQueue == nullptr)
        return;

    m_AllocatorPool.Shutdown();

    m_pFence->Release();
    m_pFence = nullptr;

    m_CommandQueue->Release();
    m_CommandQueue = nullptr;
}

uint64_t RS::DX12::DXCommandQueue::IncrementFence()
{
    std::lock_guard<std::mutex> lockGuard(m_FenceMutex);
    const uint64_t value = m_NextFenceValue.load(std::memory_order_relaxed);
    m_CommandQueue->Signal(m_pFence, value);
    m_NextFenceValue.store(value + 1, std::memory_order_release);
    return value;
}

static void UpdateLastCompleted(std::atomic<uint64_t>& lastCompleted, uint64_t completed)
{
    // Only grows, even when several threads update it at once.
    uint64_t last = lastCompleted.load(std::memory_order_relaxed);
    while (completed > last && !lastCompleted.compare_exchange_weak(last, completed, std::memory_order_relaxed))
    {
    }
}

bool RS::DX12::DXCommandQueue::IsFenceComplete(uint64_t fenceValue)
{
    RS_ASSERT(RHI::GetFenceQueue(fenceValue) == ToRHIQueueType(m_Type), "[DX12] Fence value of the {} queue checked on the {} queue.",
        RHI::ToString(RHI::GetFenceQueue(fenceValue)), RHI::ToString(ToRHIQueueType(m_Type)));

    // Avoid querying the fence value by testing against the last one seen.
    if (fenceValue <= m_LastCompletedFenceValue.load(std::memory_order_relaxed))
        return true;

    const uint64_t completed = m_pFence->GetCompletedValue();
    if (completed == UINT64_MAX)
    {
        // The device was lost: every fence counts as complete, so nothing waits forever. The last real value is kept for the report.
        DXCore::GetDXDevice()->CheckLost("checking a fence");
        return true;
    }
    UpdateLastCompleted(m_LastCompletedFenceValue, completed);
    return fenceValue <= m_LastCompletedFenceValue.load(std::memory_order_relaxed);
}

void RS::DX12::DXCommandQueue::StallForFenceLocked(uint64_t fenceValue)
{
    DXCommandQueue& producer = DXCore::GetCommandListManager()->GetQueueForFence(fenceValue);
    if (&producer == this || RHI::GetFenceCounter(fenceValue) == 0 || producer.IsFenceComplete(fenceValue))
        return; // The queue runs its own work in order, and complete fences need no wait.

    if (fenceValue >= producer.GetNextFenceValue())
    {
        // Nothing was submitted that signals this value yet. Waiting could hang the queue forever.
        RS_LOG_ERROR("[DX12] The {} queue was asked to wait for fence {} of the {} queue, which has not been submitted yet. The wait is skipped.",
            RHI::ToString(ToRHIQueueType(m_Type)), RHI::GetFenceCounter(fenceValue), RHI::ToString(RHI::GetFenceQueue(fenceValue)));
        return;
    }
    m_CommandQueue->Wait(producer.m_pFence, fenceValue);
}

void RS::DX12::DXCommandQueue::StallForFence(uint64_t fenceValue)
{
    std::lock_guard<std::mutex> lockGuard(m_FenceMutex);
    StallForFenceLocked(fenceValue);
}

void RS::DX12::DXCommandQueue::StallForProducer(DXCommandQueue& producer)
{
    StallForFence(producer.GetNextFenceValue() - 1);
}

void RS::DX12::DXCommandQueue::WaitForFence(uint64_t fenceValue)
{
    if (IsFenceComplete(fenceValue))
        return;

    // A null event makes the call block until the fence is reached. Unlike one shared event, this lets several
    // threads wait for different values at the same time.
    DXCall(m_pFence->SetEventOnCompletion(fenceValue, nullptr));
    if (m_pFence->GetCompletedValue() == UINT64_MAX)
    {
        DXCore::GetDXDevice()->CheckLost("waiting for the GPU");
        return;
    }
    UpdateLastCompleted(m_LastCompletedFenceValue, fenceValue);
}

uint64_t RS::DX12::DXCommandQueue::ExecuteCommandList(ID3D12CommandList* pList, std::span<const uint64_t> waits, const std::wstring& name)
{
    DXCall(((ID3D12GraphicsCommandList*)pList)->Close());

    std::lock_guard<std::mutex> lockGuard(m_FenceMutex);

    for (uint64_t wait : waits)
        StallForFenceLocked(wait);

    const uint64_t value = m_NextFenceValue.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> submissionLock(m_SubmissionMutex);
        Submission& submission = m_Submissions[value % m_Submissions.size()];
        submission.FenceValue = value;
        submission.Name = name;
    }

    // Kickoff the command list
    m_CommandQueue->ExecuteCommandLists(1, &pList);

    // Signal the next fence value (with the GPU), and increment it.
    m_CommandQueue->Signal(m_pFence, value);
    m_NextFenceValue.store(value + 1, std::memory_order_release);
    return value;
}

void RS::DX12::DXCommandQueue::AppendUnfinishedSubmissions(std::string& text)
{
    const uint64_t lastCompleted = m_LastCompletedFenceValue.load(std::memory_order_relaxed);
    std::vector<Submission> unfinished;
    {
        std::lock_guard<std::mutex> lock(m_SubmissionMutex);
        for (const Submission& submission : m_Submissions)
            if (submission.FenceValue > lastCompleted)
                unfinished.push_back(submission);
    }
    if (unfinished.empty())
        return;

    // Newest first: the last one is the most likely to be running.
    std::sort(unfinished.begin(), unfinished.end(), [](const Submission& a, const Submission& b) { return a.FenceValue > b.FenceValue; });
    text += std::format("\n  Submitted to the {} queue and not seen to finish (newest first):", RHI::ToString(ToRHIQueueType(m_Type)));
    for (size_t i = 0; i < unfinished.size(); ++i)
        text += std::format("{}'{}'", i == 0 ? " " : ", ", unfinished[i].Name.empty() ? "unnamed" : Utils::ToString(unfinished[i].Name));
}

ID3D12CommandAllocator* RS::DX12::DXCommandQueue::RequestAllocator()
{
    uint64_t completedFence = m_pFence->GetCompletedValue();

    return m_AllocatorPool.RequestAllocator(completedFence);
}

void RS::DX12::DXCommandQueue::DiscardAllocator(uint64_t fenceValueForReset, ID3D12CommandAllocator* pAllocator)
{
    m_AllocatorPool.DiscardAllocator(fenceValueForReset, pAllocator);
}

RS::DX12::DXCommandListManager::DXCommandListManager() :
    m_pDevice(nullptr),
    m_GraphicsQueue(D3D12_COMMAND_LIST_TYPE_DIRECT),
    m_ComputeQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE),
    m_CopyQueue(D3D12_COMMAND_LIST_TYPE_COPY)
{
}

RS::DX12::DXCommandListManager::~DXCommandListManager()
{
    Shutdown();
}

void RS::DX12::DXCommandListManager::Create(ID3D12Device* pDevice)
{
    RS_ASSERT(pDevice != nullptr);

    m_pDevice = pDevice;

    m_GraphicsQueue.Create(pDevice);
    m_ComputeQueue.Create(pDevice);
    m_CopyQueue.Create(pDevice);
}

void RS::DX12::DXCommandListManager::Shutdown()
{
    m_GraphicsQueue.Shutdown();
    m_ComputeQueue.Shutdown();
    m_CopyQueue.Shutdown();
}

void RS::DX12::DXCommandListManager::CreateNewCommandList(D3D12_COMMAND_LIST_TYPE type, ID3D12GraphicsCommandList** ppList, ID3D12CommandAllocator** ppAllocator)
{
    RS_ASSERT(type != D3D12_COMMAND_LIST_TYPE_BUNDLE, "Bundles are not yet supported");
    switch (type)
    {
    case D3D12_COMMAND_LIST_TYPE_DIRECT: *ppAllocator = m_GraphicsQueue.RequestAllocator(); break;
    case D3D12_COMMAND_LIST_TYPE_BUNDLE: break;
    case D3D12_COMMAND_LIST_TYPE_COMPUTE: *ppAllocator = m_ComputeQueue.RequestAllocator(); break;
    case D3D12_COMMAND_LIST_TYPE_COPY: *ppAllocator = m_CopyQueue.RequestAllocator(); break;
    }

    DXCall(DXCore::GetDevice()->CreateCommandList(1, type, *ppAllocator, nullptr, IID_PPV_ARGS(ppList)));
    (*ppList)->SetName(L"CommandList");
}

void RS::DX12::DXCommandListManager::WaitForFence(uint64_t fenceValue)
{
    GetQueueForFence(fenceValue).WaitForFence(fenceValue);
}
