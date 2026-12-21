#include "PreCompiled.h"
#include "DXCore.h"

#include "DXCommandContext.h"
#include "DXRootSignature.h"
#include "DXDescriptorHeap.h"
#include "DXDynamicDescriptorHeap.h"
#include "DXLinearAllocator.h"
#include "DX12/Final/DXDisplay.h"
#include "DX12/Final/DXRenderCore.h"
#include "DX12/Final/DXBindlessDescriptorHeap.h"

namespace
{
    // Many MiniEngine based systems keep static state (descriptor allocators, sampler and PSO caches) that
    // point into the device. They cannot be safely reset, so the core can only be initialized once per process.
    bool s_HasBeenDestroyed = false;
}

bool RS::DX12::DXCore::Init(const InitDesc& desc)
{
    if (IsInitialized())
    {
        RS_LOG_ERROR("[DX12] DXCore::Init called twice!");
        return false;
    }
    if (s_HasBeenDestroyed)
    {
        RS_LOG_CRITICAL("[DX12] DXCore cannot be initialized again after it was destroyed in the same process.");
        return false;
    }

    RS_LOG_INFO("[DX12] Initializing DirectX 12 core ({}).", desc.hWnd ? "with window" : "headless");

    m_spContextManager = new DXContextManager();

    DXDevice::Options options;
    options.minFeatureLevel = D3D_FEATURE_LEVEL_11_0;
    options.dxgiFlags = DXDevice::DXGIFlag::ALLOW_TEARING;
    options.enableDebugLayer = desc.enableDebugLayer;
    options.enableGPUValidation = desc.enableGPUValidation;
    options.breakOnError = desc.breakOnError;
    options.enableGPUCrashInfo = desc.enableGPUCrashInfo;
    if (!m_sDevice.Init(options))
    {
        RS_LOG_CRITICAL("[DX12] Failed to create the D3D12 device!");
        return false;
    }

    m_sCommandListManager.Create(GetDevice());

    if (!DXBindlessDescriptorHeap::Create())
        return false;

    DXRenderCore::Init();

    if (desc.hWnd)
    {
        m_spDisplay = new DXDisplay();
        if (!m_spDisplay->Init(desc.hWnd, desc.width, desc.height, desc.swapChainFormat))
        {
            RS_LOG_CRITICAL("[DX12] Failed to create the swap chain!");
            return false;
        }
        m_spDisplay->SetVSync(desc.vsync);
    }

    m_sDevice.FlushDebugMessages();
    RS_LOG_INFO("[DX12] DirectX 12 core initialized.");
    return true;
}

void RS::DX12::DXCore::FreeResource(Microsoft::WRL::ComPtr<ID3D12Resource> pResource)
{
    if (!pResource)
        return;
    FreeObject(Microsoft::WRL::ComPtr<ID3D12Pageable>(pResource));
}

void RS::DX12::DXCore::FreeObject(Microsoft::WRL::ComPtr<ID3D12Pageable> pObject)
{
    if (!pObject)
        return;

    if (!IsInitialized())
    {
        // The core is gone, so the GPU cannot use it anymore. Release it right away.
        return;
    }

    PendingRelease release = MakePendingRelease();
    release.pObject = pObject;
    std::lock_guard<std::mutex> lock(m_sPendingReleasesMutex);
    m_sPendingReleases.push_back(std::move(release));
}

void RS::DX12::DXCore::DeferCall(std::function<void()> callback)
{
    if (!callback)
        return;

    if (!IsInitialized())
    {
        callback();
        return;
    }

    PendingRelease release = MakePendingRelease();
    release.callback = std::move(callback);
    std::lock_guard<std::mutex> lock(m_sPendingReleasesMutex);
    m_sPendingReleases.push_back(std::move(release));
}

RS::DX12::DXCore::PendingRelease RS::DX12::DXCore::MakePendingRelease()
{
    PendingRelease release;
    // The graphics queue gets new work every frame, so wait for the next signal to also cover work being recorded now.
    // The other queues only need to finish what is already submitted.
    release.graphicsFence = m_sCommandListManager.GetGraphicsQueue().GetNextFenceValue();
    release.computeFence = m_sCommandListManager.GetComputeQueue().GetNextFenceValue() - 1;
    release.copyFence = m_sCommandListManager.GetCopyQueue().GetNextFenceValue() - 1;
    return release;
}

void RS::DX12::DXCore::ReleaseAllPending()
{
    for (PendingRelease& release : m_sPendingReleases)
        if (release.callback)
            release.callback();
    m_sPendingReleases.clear();
}

void RS::DX12::DXCore::ProcessDeferredReleases()
{
    if (!IsInitialized())
        return;

    // Take the finished releases out under the lock, and run them without it: a callback can free more objects.
    std::vector<PendingRelease> done;
    {
        std::lock_guard<std::mutex> lock(m_sPendingReleasesMutex);
        auto it = std::stable_partition(m_sPendingReleases.begin(), m_sPendingReleases.end(), [](const PendingRelease& release)
            {
                return !(m_sCommandListManager.GetGraphicsQueue().IsFenceComplete(release.graphicsFence)
                    && m_sCommandListManager.GetComputeQueue().IsFenceComplete(release.computeFence)
                    && m_sCommandListManager.GetCopyQueue().IsFenceComplete(release.copyFence));
            });
        done.assign(std::make_move_iterator(it), std::make_move_iterator(m_sPendingReleases.end()));
        m_sPendingReleases.erase(it, m_sPendingReleases.end());
    }
    for (PendingRelease& release : done)
        if (release.callback)
            release.callback();
}

void RS::DX12::DXCore::IdleGPU()
{
    if (!IsInitialized() || !m_sCommandListManager.GetGraphicsQueue().IsReady())
        return;
    m_sCommandListManager.IdleGPU();
    {
        std::lock_guard<std::mutex> lock(m_sPendingReleasesMutex);
        ReleaseAllPending();
    }
    m_sDevice.FlushDebugMessages();
}

void RS::DX12::DXCore::Destroy()
{
    if (m_spContextManager == nullptr)
    {
        RS_LOG_WARNING("[DX12] Trying to destroy an already destroyed core!");
        return;
    }

    RS_LOG_INFO("[DX12] Destroying DirectX 12 core.");

    if (m_sDevice.GetD3D12Device() && m_sCommandListManager.GetGraphicsQueue().IsReady())
    {
        m_sCommandListManager.IdleGPU();

        if (m_spDisplay)
        {
            m_spDisplay->Remove();
            delete m_spDisplay;
            m_spDisplay = nullptr;
        }

        DXRenderCore::Destroy();
        DXCommandContext::DestroyAllContexts();
        m_sCommandListManager.Shutdown();
        DXPSO::DestroyAll();
        DXRootSignature::DestroyAll();
        DXDynamicDescriptorHeap::DestroyAll();
        DXLinearAllocator::DestroyAll();
        DXDescriptorAllocator::DestroyAll();
        {
            std::lock_guard<std::mutex> lock(m_sPendingReleasesMutex);
            ReleaseAllPending();
        }
        DXBindlessDescriptorHeap::Destroy();
    }

    m_sDevice.Release();

    delete m_spContextManager;
    m_spContextManager = nullptr;
    s_HasBeenDestroyed = true;
}
