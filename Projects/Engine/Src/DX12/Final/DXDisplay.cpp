#include "PreCompiled.h"
#include "DXDisplay.h"

#include "DXCore.h"
#include "Graphics/RenderCore.h"
#include "DX12/Final/DXCommandContext.h"
#include "DX12/Final/DXShader.h"
#include "DX12/Final/DXConversions.h"

RS::DX12::DXDisplay::DXDisplay()
    : m_PresentSDRPSO{ { L"Core: PresentSDR" }, { L"Core: ScalePresentSDR" }, { L"Core: PresentSDR Encoded" }, { L"Core: ScalePresentSDR Encoded" } }
{
}

bool RS::DX12::DXDisplay::Init(HWND hWnd, uint32 width, uint32 height, DXGI_FORMAT format)
{
    RS_ASSERT(hWnd != nullptr, "[DX12] DXDisplay needs a window!");
    m_Width = std::max(width, 1u);
    m_Height = std::max(height, 1u);
    m_SwapChainFormat = format;

    DXDevice* pDevice = DXCore::GetDXDevice();
    DX12_FACTORY_PTR pFactory = pDevice->GetDXGIFactory();
    m_AllowTearing = (pDevice->GetDXGIFlags() & DXDevice::DXGIFlag::ALLOW_TEARING) != 0;

    DXGI_SWAP_CHAIN_DESC1 swapChainDesc = {};
    swapChainDesc.Width = m_Width;
    swapChainDesc.Height = m_Height;
    swapChainDesc.Format = format;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.BufferCount = BufferCount;
    swapChainDesc.SampleDesc.Count = 1;
    swapChainDesc.SampleDesc.Quality = 0;
    swapChainDesc.Scaling = DXGI_SCALING_NONE;
    swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    swapChainDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    swapChainDesc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH | (m_AllowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);

    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fsSwapChainDesc = {};
    fsSwapChainDesc.Windowed = TRUE;

    HRESULT hr = pFactory->CreateSwapChainForHwnd(
        DXCore::GetCommandListManager()->GetCommandQueue(),
        hWnd,
        &swapChainDesc,
        &fsSwapChainDesc,
        nullptr,
        &m_pSwapChain1);
    if (FAILED(hr))
    {
        RS_LOG_CRITICAL("[DX12] CreateSwapChainForHwnd failed (hr: 0x{:08X}). Size: {}x{}, Format: {}", (uint32)hr, m_Width, m_Height, (uint32)format);
        return false;
    }

    // The engine handles fullscreen (F11) by itself, disable DXGI's Alt+Enter.
    pFactory->MakeWindowAssociation(hWnd, DXGI_MWA_NO_ALT_ENTER);

    {
        IDXGISwapChain4* swapChain = (IDXGISwapChain4*)m_pSwapChain1;
        ComPtr<IDXGIOutput> output;
        ComPtr<IDXGIOutput6> output6;
        DXGI_OUTPUT_DESC1 outputDesc;
        UINT colorSpaceSupport;

        // Query support for ST.2084 on the display and set the color space accordingly
        if (SUCCEEDED(swapChain->GetContainingOutput(&output)) && SUCCEEDED(output.As(&output6)) &&
            SUCCEEDED(output6->GetDesc1(&outputDesc)) && outputDesc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 &&
            SUCCEEDED(swapChain->CheckColorSpaceSupport(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020, &colorSpaceSupport)) &&
            (colorSpaceSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) &&
            SUCCEEDED(swapChain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)))
        {
            m_EnableHDROutput = true;
        }
    }

    CreateBackBuffers();

    m_PresentRootSignature.Reset(4, 2);
    m_PresentRootSignature[0].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 2);
    m_PresentRootSignature[1].InitAsConstants(0, 6, D3D12_SHADER_VISIBILITY_ALL);
    m_PresentRootSignature[2].InitAsBufferSRV(2, D3D12_SHADER_VISIBILITY_PIXEL);
    m_PresentRootSignature[3].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 2);
    m_PresentRootSignature.InitStaticSampler(0, ToDXSamplerDesc(RenderCore::SamplerLinearClamp));
    m_PresentRootSignature.InitStaticSampler(1, ToDXSamplerDesc(RenderCore::SamplerPointClamp));
    m_PresentRootSignature.Finalize(L"Present");

    RHI::ShaderDesc shaderDesc{};
    shaderDesc.isInternalPath = true;
    shaderDesc.path = "Core/ScreenQuadPresentVS.hlsl";
    shaderDesc.typeFlags = ShaderTypeFlag::Vertex;
    DXShader screenQuadPresentVSShader;
    if (!screenQuadPresentVSShader.Create(shaderDesc))
    {
        RS_LOG_CRITICAL("[DX12] Failed to compile the present vertex shader '{}'.", shaderDesc.path);
        return false;
    }

    for (uint32 i = 0; i < 4; ++i)
    {
        const bool needsScaling = (i & 1) != 0;
        const bool isEncoded = (i & 2) != 0;

        shaderDesc.path = "Core/SDRPresentShader.hlsl";
        shaderDesc.typeFlags = ShaderTypeFlag::Pixel;
        shaderDesc.defines.clear();
        if (needsScaling)
            shaderDesc.defines.push_back("NEEDS_SCALING");
        if (isEncoded)
            shaderDesc.defines.push_back("SOURCE_IS_DISPLAY_ENCODED");

        DXShader pixelShader;
        if (!pixelShader.Create(shaderDesc))
        {
            RS_LOG_CRITICAL("[DX12] Failed to compile the present pixel shader '{}'.", shaderDesc.path);
            return false;
        }

        DXGraphicsPSO& pso = m_PresentSDRPSO[i];
        pso.SetRootSignature(m_PresentRootSignature);
        pso.SetRasterizerState(ToDXRasterizerDesc(RenderCore::RasterizerTwoSided));
        pso.SetBlendState(ToDXBlendDesc(RenderCore::BlendDisable));
        pso.SetDepthStencilState(ToDXDepthStencilDesc(RenderCore::DepthStateDisabled));
        pso.SetSampleMask(0xFFFFFFFF);
        pso.SetInputLayout(0, nullptr);
        pso.SetPrimitiveTopologyType(D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
        pso.SetVertexShader(screenQuadPresentVSShader);
        pso.SetPixelShader(pixelShader);
        pso.SetRenderTargetFormat(m_SwapChainFormat, DXGI_FORMAT_UNKNOWN);
        pso.SetPrimitiveRestart(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED);
        pso.Finalize(false);
        pixelShader.Release();
    }
    screenQuadPresentVSShader.Release();

    m_CurrentBufferIndex = 0;
    m_FrameIndex = 0;

    RS_LOG_INFO("[DX12] Swap chain created: {}x{}, {} buffers, format: {}, tearing: {}, HDR output: {}",
        m_Width, m_Height, BufferCount, (uint32)format, m_AllowTearing, m_EnableHDROutput);
    return true;
}

void RS::DX12::DXDisplay::Remove()
{
    if (!m_pSwapChain1)
        return;

    m_pSwapChain1->SetFullscreenState(FALSE, nullptr);
    ReleaseBackBuffers();
    m_pSwapChain1->Release();
    m_pSwapChain1 = nullptr;
}

uint RS::DX12::DXDisplay::Present(const PresentSource& source, DXGraphicsContext* pContext)
{
    RS_ASSERT(source.pResource != nullptr && source.pResource->GetResource() != nullptr, "[DX12] Cannot present a null texture!");
    RS_ASSERT(m_pSwapChain1 != nullptr, "[DX12] The swap chain is not created!");

    PresentSDR(source, pContext);

    // Tearing (no vsync) is only allowed in windowed mode with the ALLOW_TEARING flag.
    const UINT syncInterval = m_EnableVSync ? 1u : 0u;
    const UINT presentFlags = (!m_EnableVSync && m_AllowTearing) ? DXGI_PRESENT_ALLOW_TEARING : 0u;
    HRESULT hr = m_pSwapChain1->Present(syncInterval, presentFlags);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
    {
        const HRESULT reason = DXCore::GetDevice()->GetDeviceRemovedReason();
        RS_LOG_CRITICAL("[DX12] The GPU device was removed while presenting (hr: 0x{:08X}, reason: 0x{:08X})!", (uint32)hr, (uint32)reason);
        RS_ASSERT_ALWAYS("The GPU device was removed!");
    }
    else if (FAILED(hr))
    {
        RS_LOG_ERROR("[DX12] Present failed (hr: 0x{:08X}).", (uint32)hr);
    }

    m_CurrentBufferIndex = (m_CurrentBufferIndex + 1) % BufferCount;
    ++m_FrameIndex;

    DXCore::ProcessDeferredReleases();
    DXCore::GetDXDevice()->FlushDebugMessages();

    return m_CurrentBufferIndex;
}

void RS::DX12::DXDisplay::Resize(uint32 width, uint32 height)
{
    width = std::max(width, 1u);
    height = std::max(height, 1u);
    if (width == m_Width && height == m_Height)
        return;

    RS_ASSERT(m_pSwapChain1 != nullptr);
    RS_LOG_INFO("[DX12] Resizing swap chain from {}x{} to {}x{}", m_Width, m_Height, width, height);

    // All references to the back buffers must be released before ResizeBuffers.
    DXCore::IdleGPU();
    ReleaseBackBuffers();

    m_Width = width;
    m_Height = height;
    const UINT flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH | (m_AllowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0);
    DXCall(m_pSwapChain1->ResizeBuffers(BufferCount, width, height, m_SwapChainFormat, flags));

    CreateBackBuffers();
    m_CurrentBufferIndex = ((IDXGISwapChain3*)m_pSwapChain1)->GetCurrentBackBufferIndex();
}

void RS::DX12::DXDisplay::CreateBackBuffers()
{
    for (uint32_t i = 0; i < BufferCount; ++i)
    {
        ComPtr<ID3D12Resource> displayPlane;
        DXCall(m_pSwapChain1->GetBuffer(i, IID_PPV_ARGS(&displayPlane)));
        m_DisplayPlanes[i].CreateFromSwapChain(std::format(L"Swap Chain Buffer {}", i), displayPlane.Detach());
    }
}

void RS::DX12::DXDisplay::ReleaseBackBuffers()
{
    // Release right away (not deferred) since ResizeBuffers fails while any reference is alive. The GPU must be idle.
    for (uint32_t i = 0; i < BufferCount; ++i)
        m_DisplayPlanes[i].ReleaseImmediately();
}

void RS::DX12::DXDisplay::PresentSDR(const PresentSource& source, DXGraphicsContext* pContext)
{
    DXGraphicsContext& context = pContext ? *pContext : DXGraphicsContext::Begin(L"Present");

    const bool needsScaling = source.width != m_Width || source.height != m_Height;
    const uint32 psoIndex = (needsScaling ? 1u : 0u) | (source.isLinear ? 0u : 2u);

    context.BeginEvent("Present SDR");
    context.SetRootSignature(m_PresentRootSignature);
    context.SetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.TransitionResource(*source.pResource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    context.SetDynamicDescriptor(0, 0, source.srv);
    context.SetPipelineState(m_PresentSDRPSO[psoIndex]);
    if (needsScaling)
    {
        // UV offset of one source texel, used by the sharpening filter.
        context.SetConstants(1, 0.7f / (float)source.width, 0.7f / (float)source.height);
    }
    context.TransitionResource(m_DisplayPlanes[m_CurrentBufferIndex], D3D12_RESOURCE_STATE_RENDER_TARGET);
    context.SetRenderTarget(m_DisplayPlanes[m_CurrentBufferIndex].GetRTV());
    context.SetViewportAndScissor(0, 0, m_Width, m_Height);
    context.Draw(3);
    context.TransitionResource(m_DisplayPlanes[m_CurrentBufferIndex], D3D12_RESOURCE_STATE_PRESENT);
    context.EndEvent();
    context.Finish();
}
