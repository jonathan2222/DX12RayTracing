#include "PreCompiled.h"
#include "DXGPUResource.h"

#include "DX12/Final/DXCore.h"

void RS::DX12::DXGPUResource::Destroy()
{
    if (m_Alive)
    {
        // The GPU might still use the resource, so the core keeps it alive until the GPU is done with it.
        DXCore::FreeResource(m_pResource);
        m_pResource.Reset();
        m_GpuVirtualAddress = D3D12_GPU_VIRTUAL_ADDRESS_NULL;
        ++m_VersionID;
        m_Alive = false;
    }
}

bool RS::DX12::DXGPUResource::Map(uint32 subresource, const D3D12_RANGE* pReadRange, void** ppData, DataAccess access)
{
    // Debug
    D3D12_HEAP_PROPERTIES heapProperties;
    D3D12_HEAP_FLAGS heapFlags;
    GetHeapProperties(heapProperties, heapFlags);
    // Upload for write, readback for read
    RS_ASSERT(!(access == Read && heapProperties.Type != D3D12_HEAP_TYPE_READBACK), "Can only read from a resource in a readback heap!");
    RS_ASSERT(!(access == Write && heapProperties.Type != D3D12_HEAP_TYPE_UPLOAD), "Can only write to a resource in a upload heap!");

    RS_ASSERT(m_pResource != nullptr, "Cannot map a resource that has not been created!");
    const HRESULT hr = m_pResource->Map(subresource, pReadRange, ppData);
    if (FAILED(hr))
    {
        DXCore::GetDXDevice()->CheckLost("mapping a resource");
        RS_LOG_ERROR("[DX12] Failed to map resource (hr: 0x{:08X}).", (uint32)hr);
    }
    return SUCCEEDED(hr);
}

bool RS::DX12::DXGPUResource::Map(uint32 subresource, void** ppData, DataAccess access)
{
    D3D12_RANGE range;
    memset(&range, 0, sizeof(D3D12_RANGE));
    return Map(subresource, &range, ppData, access);
}

void RS::DX12::DXGPUResource::Unmap(uint32 subresource, const D3D12_RANGE* pWrittenRange)
{
    m_pResource->Unmap(subresource, pWrittenRange);
}

void RS::DX12::DXGPUResource::Unmap(uint32 subresource)
{
    D3D12_RANGE range;
    memset(&range, 0, sizeof(D3D12_RANGE));
    Unmap(subresource, &range);
}

void RS::DX12::DXGPUResource::GetHeapProperties(D3D12_HEAP_PROPERTIES& heapPropertiesOut, D3D12_HEAP_FLAGS& heapFlagsOut)
{
    m_pResource->GetHeapProperties(&heapPropertiesOut, &heapFlagsOut);
}
