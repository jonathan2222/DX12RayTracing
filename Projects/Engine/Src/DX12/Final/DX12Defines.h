#pragma once

// Use the std templated min/max
#define NOMINMAX

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <D3Dcompiler.h>
#ifdef RS_CONFIG_DEBUG
#include <dxgidebug.h>
#endif

#include <wrl.h>
//#include <combaseapi.h>
using Microsoft::WRL::ComPtr;
//#include <shellapi.h>

#include "DX12/Final/Helpers/d3dx12.h"

#define D3D12_GPU_VIRTUAL_ADDRESS_NULL      ((D3D12_GPU_VIRTUAL_ADDRESS)0)
#define D3D12_GPU_VIRTUAL_ADDRESS_UNKNOWN   ((D3D12_GPU_VIRTUAL_ADDRESS)-1)

#define DX12_DEVICE_TYPE ID3D12Device8
#define DX12_FACTORY_TYPE IDXGIFactory4
#define DX12_DEVICE_PTR DX12_DEVICE_TYPE*
#define DX12_FACTORY_PTR DX12_FACTORY_TYPE*

#define DX12_RELEASE(x)         \
    {                           \
        if (x) x->Release();    \
        x = nullptr;            \
    }


#include "Core/LaunchArguments.h"
namespace RS::DX12::_Internal
{
    inline std::string ParseHRESULT(HRESULT hr)
    {
        //_com_error err(hr);
        //LPCTSTR errMsg = err.ErrorMessage();
        //return Utils::ToString(errMsg);
        switch (hr)
        {
#define RS_DX12_HRESULT(hrV, descV) case hrV: return std::format("\thr: {} ({:#10X})\n\t\t", #hrV, (unsigned long)hrV) + std::string(descV);
#include "DX12/Dx12HResults.h"
#undef RS_DX12_HRESULT
        default:
            return std::format("Unmapped error! hr: {:#10X}", (unsigned long)hr);
        }
    }

    // DXDevice::CheckLost, for this header: logs the report if the call failed because the device was lost.
    void CheckDeviceLost(const char* pWhere);

    inline void Crash(HRESULT hr)
    {
        RS_UNUSED(hr);

        // Break in the debugger (if any) such that the failing call can be inspected, then assert since this is fatal.
        if (IsDebuggerPresent())
            __debugbreak();
        RS_ASSERT_ALWAYS("A DirectX 12 call failed with HRESULT 0x{:08X}. See the log above for details.", (uint32)hr);
    }

    template<typename StrA, typename StrB, typename StrC, typename ...Args>
    inline void DXCallInternal(StrA callString, int line, StrB file, StrC func, std::vector<ParamID> paramIDs, HRESULT hr, Args&&... args)
    {
        if (FAILED(hr))
        {
            std::string messageStr = Utils::Format(args...);
            std::string msgExtension = !messageStr.empty() ? "\n->\t" + messageStr : "";
            std::string hrErrorString = ParseHRESULT(hr);
            LOG_DETAILED(file, line, func, spdlog::level::err, "Failed to call {}{}\n{}", callString, msgExtension.c_str(), hrErrorString.c_str());
            CheckDeviceLost(callString);
            LOG_FLUSH();
            Crash(hr);
        }
        if (LaunchArguments::ContainsAny(paramIDs))
            LOG_DETAILED(file, line, func, spdlog::level::debug, "{}", callString);
    }

    template<typename StrA, typename StrB, typename StrC>
    inline void DXCallInternal(StrA callString, int line, StrB file, StrC func, std::vector<ParamID> paramIDs, HRESULT hr)
    {
        DXCallInternal(callString, line, file, func, paramIDs, hr, "");
    }
}

#define DXCall(...) \
    {   \
        std::string _callString = std::string("DXCall(") + #__VA_ARGS__ + ")"; \
        RS::DX12::_Internal::DXCallInternal(_callString.c_str(), __LINE__, __FILE__, SPDLOG_FUNCTION, {RS::LaunchParams::logAllDXCalls, RS::LaunchParams::logDXCalls}, __VA_ARGS__); \
    }

#define DXCallVerbose(...) \
    {   \
        std::string _callString2 = #__VA_ARGS__;\
        std::string _callString = std::string("DXCallVerbose(") + #__VA_ARGS__ + ")";\
        RS::DX12::_Internal::DXCallInternal(_callString.c_str(), __LINE__, __FILE__, SPDLOG_FUNCTION, {RS::LaunchParams::logAllDXCalls}, __VA_ARGS__);\
    }

#ifdef RS_CONFIG_DEBUG
/* Set the name of the DX12 resouce and make a copy of it in nameOut.
*  The argument after the name copy is a format string with its arguments after.
*   Example: DX12_SET_DEBUG_NAME_REF(heap, heapDebugName, "My heap #{}", heapIndex);
*/
#define DX12_SET_DEBUG_NAME_REF(pResource, nameOut, ...)                        \
        {                                                                           \
            nameOut = std::format(__VA_ARGS__);                                     \
            DXCallVerbose(pResource->SetName(RS::Utils::ToWString(nameOut).c_str()));   \
            if(RS::LaunchArguments::Contains(LaunchParams::logDXNamedObjects))          \
                LOG_DEBUG("Named Resource: {}", nameOut.c_str());                   \
        }
/* Set the name of the DX12 resource. The argument after is a format string with its arguments after.
*   Example: DX12_SET_DEBUG_NAME(heap, "My heap #{}", heapIndex);
*/
#define DX12_SET_DEBUG_NAME(pResource, ...)                               \
        {                                                                    \
            std::string _resource##_name = "Unname resource";                \
            DX12_SET_DEBUG_NAME_REF(pResource, _resource##_name, __VA_ARGS__); \
        }
#else
#define DX12_SET_DEBUG_NAME(resource, ...)
#endif


//--------------------------------------------------------------------------------------
// Return the BPP for a particular format
//--------------------------------------------------------------------------------------
inline uint64 BitsPerPixel(DXGI_FORMAT fmt)
{
    switch (fmt)
    {
    case DXGI_FORMAT_R32G32B32A32_TYPELESS:
    case DXGI_FORMAT_R32G32B32A32_FLOAT:
    case DXGI_FORMAT_R32G32B32A32_UINT:
    case DXGI_FORMAT_R32G32B32A32_SINT:
        return 128;

    case DXGI_FORMAT_R32G32B32_TYPELESS:
    case DXGI_FORMAT_R32G32B32_FLOAT:
    case DXGI_FORMAT_R32G32B32_UINT:
    case DXGI_FORMAT_R32G32B32_SINT:
        return 96;

    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_UNORM:
    case DXGI_FORMAT_R16G16B16A16_UINT:
    case DXGI_FORMAT_R16G16B16A16_SNORM:
    case DXGI_FORMAT_R16G16B16A16_SINT:
    case DXGI_FORMAT_R32G32_TYPELESS:
    case DXGI_FORMAT_R32G32_FLOAT:
    case DXGI_FORMAT_R32G32_UINT:
    case DXGI_FORMAT_R32G32_SINT:
    case DXGI_FORMAT_R32G8X24_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
    case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
    case DXGI_FORMAT_X32_TYPELESS_G8X24_UINT:
    case DXGI_FORMAT_Y416:
    case DXGI_FORMAT_Y210:
    case DXGI_FORMAT_Y216:
        return 64;

    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R10G10B10A2_UINT:
    case DXGI_FORMAT_R11G11B10_FLOAT:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_UINT:
    case DXGI_FORMAT_R8G8B8A8_SNORM:
    case DXGI_FORMAT_R8G8B8A8_SINT:
    case DXGI_FORMAT_R16G16_TYPELESS:
    case DXGI_FORMAT_R16G16_FLOAT:
    case DXGI_FORMAT_R16G16_UNORM:
    case DXGI_FORMAT_R16G16_UINT:
    case DXGI_FORMAT_R16G16_SNORM:
    case DXGI_FORMAT_R16G16_SINT:
    case DXGI_FORMAT_R32_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT:
    case DXGI_FORMAT_R32_FLOAT:
    case DXGI_FORMAT_R32_UINT:
    case DXGI_FORMAT_R32_SINT:
    case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
    case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
    case DXGI_FORMAT_X24_TYPELESS_G8_UINT:
    case DXGI_FORMAT_R9G9B9E5_SHAREDEXP:
    case DXGI_FORMAT_R8G8_B8G8_UNORM:
    case DXGI_FORMAT_G8R8_G8B8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8X8_TYPELESS:
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
    case DXGI_FORMAT_AYUV:
    case DXGI_FORMAT_Y410:
    case DXGI_FORMAT_YUY2:
        return 32;

    case DXGI_FORMAT_P010:
    case DXGI_FORMAT_P016:
        return 24;

    case DXGI_FORMAT_R8G8_TYPELESS:
    case DXGI_FORMAT_R8G8_UNORM:
    case DXGI_FORMAT_R8G8_UINT:
    case DXGI_FORMAT_R8G8_SNORM:
    case DXGI_FORMAT_R8G8_SINT:
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_R16_FLOAT:
    case DXGI_FORMAT_D16_UNORM:
    case DXGI_FORMAT_R16_UNORM:
    case DXGI_FORMAT_R16_UINT:
    case DXGI_FORMAT_R16_SNORM:
    case DXGI_FORMAT_R16_SINT:
    case DXGI_FORMAT_B5G6R5_UNORM:
    case DXGI_FORMAT_B5G5R5A1_UNORM:
    case DXGI_FORMAT_A8P8:
    case DXGI_FORMAT_B4G4R4A4_UNORM:
        return 16;

    case DXGI_FORMAT_NV12:
    case DXGI_FORMAT_420_OPAQUE:
    case DXGI_FORMAT_NV11:
        return 12;

    case DXGI_FORMAT_R8_TYPELESS:
    case DXGI_FORMAT_R8_UNORM:
    case DXGI_FORMAT_R8_UINT:
    case DXGI_FORMAT_R8_SNORM:
    case DXGI_FORMAT_R8_SINT:
    case DXGI_FORMAT_A8_UNORM:
    case DXGI_FORMAT_AI44:
    case DXGI_FORMAT_IA44:
    case DXGI_FORMAT_P8:
        return 8;

    case DXGI_FORMAT_R1_UNORM:
        return 1;

    case DXGI_FORMAT_BC1_TYPELESS:
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB:
    case DXGI_FORMAT_BC4_TYPELESS:
    case DXGI_FORMAT_BC4_UNORM:
    case DXGI_FORMAT_BC4_SNORM:
        return 4;

    case DXGI_FORMAT_BC2_TYPELESS:
    case DXGI_FORMAT_BC2_UNORM:
    case DXGI_FORMAT_BC2_UNORM_SRGB:
    case DXGI_FORMAT_BC3_TYPELESS:
    case DXGI_FORMAT_BC3_UNORM:
    case DXGI_FORMAT_BC3_UNORM_SRGB:
    case DXGI_FORMAT_BC5_TYPELESS:
    case DXGI_FORMAT_BC5_UNORM:
    case DXGI_FORMAT_BC5_SNORM:
    case DXGI_FORMAT_BC6H_TYPELESS:
    case DXGI_FORMAT_BC6H_UF16:
    case DXGI_FORMAT_BC6H_SF16:
    case DXGI_FORMAT_BC7_TYPELESS:
    case DXGI_FORMAT_BC7_UNORM:
    case DXGI_FORMAT_BC7_UNORM_SRGB:
        return 8;

    default:
        return 0;
    }
}
