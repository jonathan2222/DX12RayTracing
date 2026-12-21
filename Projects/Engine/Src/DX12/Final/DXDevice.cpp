#include "PreCompiled.h"
#include "DXDevice.h"

#include "DX12/Final/DXCore.h"
#include "Utils/Utils.h"

#include <dxgidebug.h>

namespace
{
    // Forwards one D3D12 debug layer message to the engine log.
    void LogD3D12Message(D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id, const char* pDescription)
    {
        switch (severity)
        {
        case D3D12_MESSAGE_SEVERITY_CORRUPTION:
            RS_LOG_CRITICAL("[D3D12 Debug Layer] CORRUPTION (id {}): {}", (int)id, pDescription);
            LOG_FLUSH();
            break;
        case D3D12_MESSAGE_SEVERITY_ERROR:
            RS_LOG_ERROR("[D3D12 Debug Layer] (id {}): {}", (int)id, pDescription);
            break;
        case D3D12_MESSAGE_SEVERITY_WARNING:
            RS_LOG_WARNING("[D3D12 Debug Layer] (id {}): {}", (int)id, pDescription);
            break;
        default:
            RS_LOG_DEBUG("[D3D12 Debug Layer] (id {}): {}", (int)id, pDescription);
            break;
        }
    }

    void __stdcall D3D12MessageCallback(D3D12_MESSAGE_CATEGORY category, D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id, LPCSTR pDescription, void* pContext)
    {
        RS_UNUSED(category);
        RS_UNUSED(pContext);
        LogD3D12Message(severity, id, pDescription);
    }
}

bool RS::DX12::DXDevice::Init(const Options& options)
{
    m_Options = options;
    m_DxgiFlags = options.dxgiFlags;

    if (options.enableGPUCrashInfo || options.enableDebugLayer)
        EnableGPUCrashInfo();
    if (!CreateFactory())
        return false;
    if (!FetchDX12Adapter(&m_pAdapter))
        return false;
    if (!CreateDevice())
        return false;

    SetupInfoQueue();
    return true;
}

void RS::DX12::DXDevice::Release()
{
    FlushDebugMessages();

    if (m_pInfoQueue)
    {
        if (m_UsesInfoQueueCallback)
        {
            ComPtr<ID3D12InfoQueue1> pInfoQueue1;
            if (SUCCEEDED(m_pInfoQueue->QueryInterface(IID_PPV_ARGS(&pInfoQueue1))))
                pInfoQueue1->UnregisterMessageCallback(m_InfoQueueCallbackCookie);
            m_UsesInfoQueueCallback = false;
        }
        DX12_RELEASE(m_pInfoQueue);
    }

    DX12_RELEASE(m_pFactory);
    DX12_RELEASE(m_pAdapter);

    if (m_pDevice)
    {
        // Report live objects to find leaks. Only possible with the debug layer.
        if (m_DebugLayerEnabled)
        {
            ComPtr<ID3D12DebugDevice> pDebugDevice;
            if (SUCCEEDED(m_pDevice->QueryInterface(IID_PPV_ARGS(&pDebugDevice))))
            {
                const ULONG refCount = m_pDevice->Release();
                m_pDevice = nullptr;
                if (refCount > 1) // The debug device holds one reference.
                {
                    RS_LOG_WARNING("[DX12] The D3D12 device still has {} references when released. Live objects are reported to the debugger output.", refCount - 1);
                    pDebugDevice->ReportLiveDeviceObjects(D3D12_RLDO_SUMMARY | D3D12_RLDO_IGNORE_INTERNAL);
                }
            }
        }
        DX12_RELEASE(m_pDevice);
    }
    m_DebugLayerEnabled = false;
}

void RS::DX12::DXDevice::FlushDebugMessages()
{
    if (!m_pInfoQueue || m_UsesInfoQueueCallback)
        return;

    std::lock_guard<std::mutex> lock(m_DebugMessageMutex);
    const UINT64 messageCount = m_pInfoQueue->GetNumStoredMessages();
    for (UINT64 i = 0; i < messageCount; ++i)
    {
        SIZE_T messageSize = 0;
        if (FAILED(m_pInfoQueue->GetMessage(i, nullptr, &messageSize)) || messageSize == 0)
            continue;
        std::vector<uint8> buffer(messageSize);
        D3D12_MESSAGE* pMessage = (D3D12_MESSAGE*)buffer.data();
        if (SUCCEEDED(m_pInfoQueue->GetMessage(i, pMessage, &messageSize)))
            LogD3D12Message(pMessage->Severity, pMessage->ID, pMessage->pDescription);
    }
    m_pInfoQueue->ClearStoredMessages();
}

const char* RS::DX12::DXDevice::FeatureLevelToString(D3D_FEATURE_LEVEL level)
{
    switch (level)
    {
    case D3D_FEATURE_LEVEL_1_0_CORE:    return "1.0 Core";
    case D3D_FEATURE_LEVEL_9_1:         return "9.1";
    case D3D_FEATURE_LEVEL_9_2:         return "9.2";
    case D3D_FEATURE_LEVEL_9_3:         return "9.3";
    case D3D_FEATURE_LEVEL_10_0:        return "10.0";
    case D3D_FEATURE_LEVEL_10_1:        return "10.1";
    case D3D_FEATURE_LEVEL_11_0:        return "11.0";
    case D3D_FEATURE_LEVEL_11_1:        return "11.1";
    case D3D_FEATURE_LEVEL_12_0:        return "12.0";
    case D3D_FEATURE_LEVEL_12_1:        return "12.1";
    case D3D_FEATURE_LEVEL_12_2:        return "12.2";
    default:                            return "Unknown";
    }
}

bool RS::DX12::DXDevice::CreateFactory()
{
    bool debugDXGI = false;
    m_DebugLayerEnabled = false;

    if (m_Options.enableDebugLayer)
    {
        ComPtr<ID3D12Debug> debugInterface;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugInterface))))
        {
            debugInterface->EnableDebugLayer();
            m_DebugLayerEnabled = true;
            RS_LOG_INFO("[DX12] D3D12 debug layer enabled.");

            if (m_Options.enableGPUValidation)
            {
                ComPtr<ID3D12Debug1> debugInterface1;
                if (SUCCEEDED(debugInterface.As(&debugInterface1)))
                {
                    debugInterface1->SetEnableGPUBasedValidation(TRUE);
                    RS_LOG_INFO("[DX12] D3D12 GPU based validation enabled. Expect lower performance.");
                }
                else
                    RS_LOG_WARNING("[DX12] GPU based validation was requested but ID3D12Debug1 is not available.");
            }
        }
        else
        {
            RS_LOG_WARNING("[DX12] The D3D12 debug layer was requested but is not available. Install the 'Graphics Tools' Windows feature to get it.");
        }

        ComPtr<IDXGIInfoQueue> dxgiInfoQueue;
        if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgiInfoQueue))))
        {
            HRESULT hr = CreateDXGIFactory2(DXGI_CREATE_FACTORY_DEBUG, IID_PPV_ARGS(&m_pFactory));
            if (SUCCEEDED(hr))
            {
                debugDXGI = true;
                if (m_Options.breakOnError)
                {
                    dxgiInfoQueue->SetBreakOnSeverity(DXGI_DEBUG_ALL, DXGI_INFO_QUEUE_MESSAGE_SEVERITY_ERROR, true);
                    dxgiInfoQueue->SetBreakOnSeverity(DXGI_DEBUG_ALL, DXGI_INFO_QUEUE_MESSAGE_SEVERITY_CORRUPTION, true);
                }
            }
            else
                RS_LOG_WARNING("[DX12] Failed to create a debug DXGI factory (hr: 0x{:08X}). Using a normal factory.", (uint32)hr);
        }
        else
        {
            RS_LOG_WARNING("[DX12] Failed to get the DXGI debug info queue.");
        }
    }

    if (!debugDXGI)
    {
        HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&m_pFactory));
        if (FAILED(hr))
        {
            RS_LOG_CRITICAL("[DX12] Failed to create the DXGI factory (hr: 0x{:08X}).", (uint32)hr);
            return false;
        }
    }

    // Check for tearing support, needed for variable refresh rate displays and for presenting without vsync in windowed mode.
    if (m_DxgiFlags & (DXGIFlag::ALLOW_TEARING | DXGIFlag::REQUIRE_TEARING_SUPPORT))
    {
        BOOL allowTearing = FALSE;
        ComPtr<IDXGIFactory5> factory5;
        HRESULT hr = m_pFactory->QueryInterface(IID_PPV_ARGS(&factory5));
        if (SUCCEEDED(hr))
            hr = factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof(allowTearing));

        if (FAILED(hr) || !allowTearing)
        {
            if (m_DxgiFlags & DXGIFlag::REQUIRE_TEARING_SUPPORT)
            {
                RS_LOG_CRITICAL("[DX12] Tearing is required but not supported by this device!");
                return false;
            }
            RS_LOG_WARNING("[DX12] Variable refresh rate (tearing) displays are not supported.");
            m_DxgiFlags &= ~DXGIFlag::ALLOW_TEARING;
        }
        else
        {
            m_DxgiFlags |= DXGIFlag::ALLOW_TEARING;
        }
    }
    return true;
}

bool RS::DX12::DXDevice::FetchDX12Adapter(IDXGIAdapter1** ppAdapter)
{
    *ppAdapter = nullptr;

    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIFactory6> factory6;
    if (FAILED(m_pFactory->QueryInterface(IID_PPV_ARGS(&factory6))))
    {
        RS_LOG_CRITICAL("[DX12] IDXGIFactory6 is not supported. Update Windows to use this engine.");
        return false;
    }

    for (uint32 adapterID = 0; DXGI_ERROR_NOT_FOUND != factory6->EnumAdapterByGpuPreference((UINT)adapterID, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)); ++adapterID)
    {
        DXGI_ADAPTER_DESC1 desc;
        if (FAILED(adapter->GetDesc1(&desc)))
            continue;

        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
        {
            RS_LOG_DEBUG("[DX12] Skipping software adapter {}: {}", adapterID, Utils::ToString(desc.Description));
            continue;
        }

        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), m_Options.minFeatureLevel, _uuidof(ID3D12Device), nullptr)))
        {
            m_AdapterInfo.name = Utils::ToString(desc.Description);
            m_AdapterInfo.vendorID = desc.VendorId;
            m_AdapterInfo.deviceID = desc.DeviceId;
            m_AdapterInfo.dedicatedVideoMemory = desc.DedicatedVideoMemory;
            RS_LOG_INFO("[DX12] Direct3D Adapter({}): VID: {:04X}, PID: {:04X}, VRAM: {} MB - {}", adapterID, desc.VendorId, desc.DeviceId,
                desc.DedicatedVideoMemory / (1024 * 1024), m_AdapterInfo.name);
            break;
        }
        adapter.Reset();
    }

    if (!adapter)
    {
        // Fall back to the software rasterizer (WARP). Slow, but lets tests run on machines without a GPU.
        if (SUCCEEDED(m_pFactory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))))
        {
            m_AdapterInfo.name = "WARP (software)";
            RS_LOG_WARNING("[DX12] No hardware adapter supports feature level {}. Using the WARP software adapter.", FeatureLevelToString(m_Options.minFeatureLevel));
        }
    }

    if (!adapter)
    {
        RS_LOG_CRITICAL("[DX12] No Direct3D 12 adapter is available!");
        return false;
    }

    *ppAdapter = adapter.Detach();
    return true;
}

bool RS::DX12::DXDevice::CreateDevice()
{
    HRESULT hr = D3D12CreateDevice(m_pAdapter, m_Options.minFeatureLevel, IID_PPV_ARGS(&m_pDevice));
    if (FAILED(hr))
    {
        RS_LOG_CRITICAL("[DX12] D3D12CreateDevice failed (hr: 0x{:08X}). The device might not support {}.", (uint32)hr, "ID3D12Device8");
        return false;
    }
    DX12_SET_DEBUG_NAME(m_pDevice, "D3D12 Device");

    static const D3D_FEATURE_LEVEL s_FeatureLevels[] =
    {
        D3D_FEATURE_LEVEL_12_2,
        D3D_FEATURE_LEVEL_12_1,
        D3D_FEATURE_LEVEL_12_0,
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };

    D3D12_FEATURE_DATA_FEATURE_LEVELS featLevels = { _countof(s_FeatureLevels), s_FeatureLevels, D3D_FEATURE_LEVEL_11_0 };
    hr = m_pDevice->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &featLevels, sizeof(featLevels));
    m_AdapterInfo.featureLevel = SUCCEEDED(hr) ? featLevels.MaxSupportedFeatureLevel : m_Options.minFeatureLevel;
    RS_LOG_INFO("[DX12] Direct3D Feature Level: {}", FeatureLevelToString(m_AdapterInfo.featureLevel));
    return true;
}

void RS::DX12::DXDevice::SetupInfoQueue()
{
    if (!m_DebugLayerEnabled)
        return;

    if (FAILED(m_pDevice->QueryInterface(IID_PPV_ARGS(&m_pInfoQueue))))
    {
        RS_LOG_WARNING("[DX12] Could not get the D3D12 info queue. Debug layer messages will not be logged.");
        return;
    }

    if (m_Options.breakOnError)
    {
        m_pInfoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, true);
        m_pInfoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, true);
    }

    // Messages that are noise for this engine.
    D3D12_MESSAGE_SEVERITY denySeverities[] =
    {
        D3D12_MESSAGE_SEVERITY_INFO
    };
    D3D12_MESSAGE_ID denyIds[] =
    {
        // Happens when a descriptor table has unused slots, which is fine for us.
        D3D12_MESSAGE_ID_INVALID_DESCRIPTOR_HANDLE,
        // Shaders may write to fewer render targets than bound.
        D3D12_MESSAGE_ID_CREATEGRAPHICSPIPELINESTATE_PS_OUTPUT_RT_OUTPUT_MISMATCH,
        // Unused tables are left unbound.
        D3D12_MESSAGE_ID_COMMAND_LIST_DESCRIPTOR_TABLE_NOT_SET,
        // The state tracker can transition the same subresource twice in one batch.
        D3D12_MESSAGE_ID_RESOURCE_BARRIER_DUPLICATE_SUBRESOURCE_TRANSITIONS,
        D3D12_MESSAGE_ID_RESOLVE_QUERY_INVALID_QUERY_STATE,
        D3D12_MESSAGE_ID_MAP_INVALID_NULLRANGE,
        D3D12_MESSAGE_ID_UNMAP_INVALID_NULLRANGE,
        // Clearing with a different color than the optimized clear value is valid, only slower.
        D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE,
        D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE,
    };
    D3D12_INFO_QUEUE_FILTER filter = {};
    filter.DenyList.NumSeverities = _countof(denySeverities);
    filter.DenyList.pSeverityList = denySeverities;
    filter.DenyList.NumIDs = _countof(denyIds);
    filter.DenyList.pIDList = denyIds;
    m_pInfoQueue->PushStorageFilter(&filter);

    // Prefer a callback (Windows 11+) such that messages are logged the moment they happen.
    ComPtr<ID3D12InfoQueue1> pInfoQueue1;
    if (SUCCEEDED(m_pInfoQueue->QueryInterface(IID_PPV_ARGS(&pInfoQueue1))))
    {
        HRESULT hr = pInfoQueue1->RegisterMessageCallback(D3D12MessageCallback, D3D12_MESSAGE_CALLBACK_FLAG_NONE, nullptr, &m_InfoQueueCallbackCookie);
        m_UsesInfoQueueCallback = SUCCEEDED(hr);
    }
    RS_LOG_INFO("[DX12] Debug layer messages are forwarded to the log ({}).", m_UsesInfoQueueCallback ? "callback" : "polled after each submit");
}

namespace
{
    const char* DeviceLostReasonToString(HRESULT reason)
    {
        switch (reason)
        {
        case DXGI_ERROR_DEVICE_HUNG:            return "DEVICE_HUNG: the GPU hung or crashed on submitted work. Look for a shader that never ends, reads out of bounds or does something undefined";
        case DXGI_ERROR_DEVICE_REMOVED:         return "DEVICE_REMOVED: the GPU was removed, its driver was updated, or RemoveDevice was called";
        case DXGI_ERROR_DEVICE_RESET:           return "DEVICE_RESET: the GPU was reset because of a badly formed command, maybe from another application";
        case DXGI_ERROR_DRIVER_INTERNAL_ERROR:  return "DRIVER_INTERNAL_ERROR: the driver failed";
        case DXGI_ERROR_INVALID_CALL:           return "INVALID_CALL: invalid API use. Run with the debug layer to see which call";
        case DXGI_ERROR_ACCESS_DENIED:          return "ACCESS_DENIED: the GPU used memory in a way that is not allowed";
        case E_OUTOFMEMORY:                     return "E_OUTOFMEMORY: out of memory";
        default:                                return "unknown reason";
        }
    }

    std::string BreadcrumbToString(D3D12_AUTO_BREADCRUMB_OP op)
    {
        switch (op)
        {
        case D3D12_AUTO_BREADCRUMB_OP_SETMARKER:                                return "SetMarker";
        case D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT:                               return "BeginEvent";
        case D3D12_AUTO_BREADCRUMB_OP_ENDEVENT:                                 return "EndEvent";
        case D3D12_AUTO_BREADCRUMB_OP_DRAWINSTANCED:                            return "DrawInstanced";
        case D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED:                     return "DrawIndexedInstanced";
        case D3D12_AUTO_BREADCRUMB_OP_EXECUTEINDIRECT:                          return "ExecuteIndirect";
        case D3D12_AUTO_BREADCRUMB_OP_DISPATCH:                                 return "Dispatch";
        case D3D12_AUTO_BREADCRUMB_OP_COPYBUFFERREGION:                         return "CopyBufferRegion";
        case D3D12_AUTO_BREADCRUMB_OP_COPYTEXTUREREGION:                        return "CopyTextureRegion";
        case D3D12_AUTO_BREADCRUMB_OP_COPYRESOURCE:                             return "CopyResource";
        case D3D12_AUTO_BREADCRUMB_OP_RESOLVESUBRESOURCE:                       return "ResolveSubresource";
        case D3D12_AUTO_BREADCRUMB_OP_CLEARRENDERTARGETVIEW:                    return "ClearRenderTargetView";
        case D3D12_AUTO_BREADCRUMB_OP_CLEARUNORDEREDACCESSVIEW:                 return "ClearUnorderedAccessView";
        case D3D12_AUTO_BREADCRUMB_OP_CLEARDEPTHSTENCILVIEW:                    return "ClearDepthStencilView";
        case D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER:                          return "ResourceBarrier";
        case D3D12_AUTO_BREADCRUMB_OP_PRESENT:                                  return "Present";
        case D3D12_AUTO_BREADCRUMB_OP_RESOLVEQUERYDATA:                         return "ResolveQueryData";
        case D3D12_AUTO_BREADCRUMB_OP_BUILDRAYTRACINGACCELERATIONSTRUCTURE:     return "BuildRaytracingAccelerationStructure";
        case D3D12_AUTO_BREADCRUMB_OP_COPYRAYTRACINGACCELERATIONSTRUCTURE:      return "CopyRaytracingAccelerationStructure";
        case D3D12_AUTO_BREADCRUMB_OP_DISPATCHRAYS:                             return "DispatchRays";
        case D3D12_AUTO_BREADCRUMB_OP_DISPATCHMESH:                             return "DispatchMesh";
        case D3D12_AUTO_BREADCRUMB_OP_BEGIN_COMMAND_LIST:                       return "BeginCommandList";
        default:                                                                return std::format("Op{}", (uint32)op); // D3D12_AUTO_BREADCRUMB_OP
        }
    }

    std::string DredName(const wchar_t* pName, const char* pNameA)
    {
        return pName ? RS::Utils::ToString(pName) : pNameA ? std::string(pNameA) : std::string("unnamed");
    }

    // The commands around the one each unfinished command list stopped at.
    void AppendBreadcrumbs(ID3D12DeviceRemovedExtendedData1* pDred, std::string& text)
    {
        D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 output = {};
        if (FAILED(pDred->GetAutoBreadcrumbsOutput1(&output)))
        {
            text += "\n  Breadcrumbs: none recorded.";
            return;
        }

        constexpr uint32 MaxLists = 8, CommandsBefore = 6, CommandsAfter = 3;
        uint32 unfinished = 0;
        for (const D3D12_AUTO_BREADCRUMB_NODE1* pNode = output.pHeadAutoBreadcrumbNode; pNode; pNode = pNode->pNext)
        {
            // The number of commands the GPU finished. 0 is a list it never started.
            const uint32 finished = pNode->pLastBreadcrumbValue ? *pNode->pLastBreadcrumbValue : 0;
            if (finished == 0 || finished >= pNode->BreadcrumbCount)
                continue;
            if (++unfinished > MaxLists)
                continue;

            text += std::format("\n  Command list '{}' stopped after {} of {} commands:",
                DredName(pNode->pCommandListDebugNameW, pNode->pCommandListDebugNameA), finished, pNode->BreadcrumbCount);
            const uint32 first = finished > CommandsBefore ? finished - CommandsBefore : 0;
            const uint32 end = std::min(finished + 1 + CommandsAfter, pNode->BreadcrumbCount);
            for (uint32 i = first; i < end; ++i)
                text += std::format("{}{}{}", i == first ? " " : ", ", i == finished ? "--> " : "", BreadcrumbToString(pNode->pCommandHistory[i]));

            // The last event or marker recorded before it.
            const wchar_t* pContext = nullptr;
            for (uint32 i = 0; i < pNode->BreadcrumbContextsCount; ++i)
                if (pNode->pBreadcrumbContexts[i].BreadcrumbIndex <= finished)
                    pContext = pNode->pBreadcrumbContexts[i].pContextString;
            if (pContext)
                text += std::format(" (after event '{}')", RS::Utils::ToString(pContext));
        }
        if (unfinished == 0)
            text += "\n  Breadcrumbs: no command list stopped halfway. The GPU may report a crash after it marked the commands as finished.";
        else if (unfinished > MaxLists)
            text += std::format("\n  ... and {} more unfinished command lists.", unfinished - MaxLists);
    }

    void AppendPageFault(ID3D12DeviceRemovedExtendedData1* pDred, std::string& text)
    {
        D3D12_DRED_PAGE_FAULT_OUTPUT1 output = {};
        if (FAILED(pDred->GetPageFaultAllocationOutput1(&output)) || output.PageFaultVA == 0)
        {
            text += "\n  Page fault: none reported.";
            return;
        }

        text += std::format("\n  Page fault at GPU address 0x{:X}.", output.PageFaultVA);
        auto append = [&](const char* pTitle, const D3D12_DRED_ALLOCATION_NODE1* pNode)
            {
                constexpr uint32 MaxNames = 8;
                uint32 count = 0;
                for (; pNode && count < MaxNames; pNode = pNode->pNext, ++count)
                    text += std::format("{}'{}'", count == 0 ? pTitle : ", ", DredName(pNode->ObjectNameW, pNode->ObjectNameA));
            };
        append(" Resources there: ", output.pHeadExistingAllocationNode);
        append(" Recently freed there: ", output.pHeadRecentFreedAllocationNode);
    }
}

bool RS::DX12::DXDevice::CheckLost(const char* pWhere)
{
    if (!m_pDevice)
        return false;
    const HRESULT reason = m_pDevice->GetDeviceRemovedReason();
    if (SUCCEEDED(reason))
        return false;
    if (m_IsLost.exchange(true))
        return true; // Reported already.

    std::string text = std::format("[DX12] The GPU device was lost. Noticed in: {}.\n  Reason: 0x{:08X} {}.", pWhere, (uint32)reason, DeviceLostReasonToString(reason));
    DXCore::GetCommandListManager()->AppendUnfinishedSubmissions(text);

    ComPtr<ID3D12DeviceRemovedExtendedData1> pDred;
    if (m_GPUCrashInfoEnabled && SUCCEEDED(m_pDevice->QueryInterface(IID_PPV_ARGS(&pDred))))
    {
        AppendBreadcrumbs(pDred.Get(), text);
        AppendPageFault(pDred.Get(), text);
    }
    else
    {
        text += "\n  Run with -gpuCrashInfo (or the debug layer) to also log the commands the GPU stopped at and page faults.";
    }
    text += "\n  Nothing works on this device anymore: errors after this one are most likely caused by it.";
    RS_LOG_CRITICAL("{}", text);
    LOG_FLUSH();
    return true;
}

void RS::DX12::_Internal::CheckDeviceLost(const char* pWhere)
{
    DXCore::GetDXDevice()->CheckLost(pWhere);
}

void RS::DX12::DXDevice::EnableGPUCrashInfo()
{
    // DRED (Device Removed Extended Data). Must be turned on before the device is created.
    ComPtr<ID3D12DeviceRemovedExtendedDataSettings1> pSettings;
    if (FAILED(D3D12GetDebugInterface(IID_PPV_ARGS(&pSettings))))
    {
        RS_LOG_WARNING("[DX12] GPU crash info (DRED) is not available.");
        return;
    }
    pSettings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    pSettings->SetBreadcrumbContextEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    pSettings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    m_GPUCrashInfoEnabled = true;
    RS_LOG_INFO("[DX12] GPU crash info (DRED) enabled.");
}
