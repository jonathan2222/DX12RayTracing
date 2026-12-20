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
#include "DXPipelineState.h"

#include "DX12/Final/DXCore.h"
#include "DX12/Final/DXCommandContext.h"
#include "Utils/Misc/HashUtils.h"


#include <map>
#include <thread>
#include <mutex>

static std::map< size_t, ComPtr<ID3D12PipelineState> > s_GraphicsPSOHashMap;
static std::map< size_t, ComPtr<ID3D12PipelineState> > s_ComputePSOHashMap;

RS::DX12::DXPSO::~DXPSO()
{
    // Stop shader hot-reloading from touching this PSO.
    if (DXCore::GetContextManager())
        DXCore::GetContextManager()->OnPSODestroyed(m_ID);
}

void RS::DX12::DXPSO::DestroyAll(void)
{
    s_GraphicsPSOHashMap.clear();
    s_ComputePSOHashMap.clear();
}

void RS::DX12::DXPSO::SetShader(DXShader& shader)
{
    uint32 shaderIndex = UINT32_MAX;
    ShaderTypeFlags shaderTypes = shader.GetTypes();
    while (Utils::ForwardBitScan(shaderTypes, shaderIndex))
    {
        Utils::ClearBit(shaderTypes.Get(), shaderIndex);
        ShaderTypeFlags shaderType = 1 << shaderIndex;
        SetShaderType(shaderType, shader);
    }
}

void RS::DX12::DXPSO::SetShaderTypes(ShaderTypeFlag types, DXShader& shader)
{
    uint32 shaderIndex = UINT32_MAX;
    ShaderTypeFlags shaderTypes = types;
    while (Utils::ForwardBitScan(shaderTypes, shaderIndex))
    {
        Utils::ClearBit(shaderTypes.Get(), shaderIndex);
        ShaderTypeFlags shaderType = 1 << shaderIndex;
        SetShaderType(shaderType, shader);
    }
}

void RS::DX12::DXPSO::SetShaderDescription(const RHI::ShaderDesc& desc, const ShaderTypeFlags& type, IDxcBlob* pShaderBlob)
{
    RS_ASSERT(Utils::IsPowerOfTwo(type), "Cannot pass in more shader types, only one is allowed!");
    RS_ASSERT(pShaderBlob != nullptr, "Shader '{}' has no compiled {} stage!", desc.path, type.GetName());
    std::string key = RHI::Shader::GetDiskPath(desc.path, desc.isInternalPath);
    auto it = m_ShaderDescs.find(key);
    if (it != m_ShaderDescs.end())
        it->second.types |= type.GetConst();
    else
        m_ShaderDescs[key] = ShaderBundle{.description = desc, .types = type.GetConst()};

    const uint32 index = Utils::IndexOfPow2Bit(type.GetConst());
    // Hash the compiled byte code. Two pipelines can only share a PSO if the shaders are identical.
    m_HashCodeShaders[index] = Utils::Hash64Bytes(pShaderBlob->GetBufferPointer(), pShaderBlob->GetBufferSize());

    m_ShaderFlags |= type;
}

void RS::DX12::DXPSO::ResetHashes()
{
    m_HashCodeRootSignature = 0u;
    for (uint64& hash : m_HashCodeShaders)
        hash = 0u;
    m_ShaderFlags = ShaderTypeFlag::NONE;
    m_HashCode = 0u;
    ResetHashesInternal();
}

void RS::DX12::DXPSO::ValidateHashes()
{
    RS_ASSERT(m_HashCodeRootSignature != 0u, "Missing Root signature! Did you forget to call SetRootSignature?");
    uint64 shaderHash = 0u;
    for (uint8 i = 0u; i < ShaderTypeFlags::COUNT - 1u; i++)
    {
        uint shaderType = m_ShaderFlags & (1 << i);
        if (shaderType != 0u)
            RS_ASSERT(m_HashCodeShaders[i] != 0u, "Missing Shader Type ({})! Did you forget to call SetShader?", ShaderTypeFlags::GetName(shaderType));
        shaderHash += m_HashCodeShaders[i];
    }
    RS_ASSERT(shaderHash != 0u, "Missing Shader! Did you forget to call SetShader?");

    ValidateHashesInternal();
}

RS::DX12::DXGraphicsPSO::DXGraphicsPSO(const wchar_t* Name)
    : DXPSO(Name)
{
    ZeroMemory(&m_PSODesc, sizeof(m_PSODesc));
    m_PSODesc.NodeMask = 1;
    m_PSODesc.SampleMask = 0xFFFFFFFFu;
    m_PSODesc.SampleDesc.Count = 1;
    m_PSODesc.InputLayout.NumElements = 0;
}

void RS::DX12::DXGraphicsPSO::SetBlendState(const D3D12_BLEND_DESC& BlendDesc)
{
    m_PSODesc.BlendState = BlendDesc;
    m_HashCodeBlendState = Utils::Hash64State(&BlendDesc);
}

void RS::DX12::DXGraphicsPSO::SetRasterizerState(const D3D12_RASTERIZER_DESC& RasterizerDesc)
{
    m_PSODesc.RasterizerState = RasterizerDesc;
    m_HashCodeRasterizerState = Utils::Hash64State(&RasterizerDesc);
}

void RS::DX12::DXGraphicsPSO::SetDepthStencilState(const D3D12_DEPTH_STENCIL_DESC& DepthStencilDesc)
{
    m_PSODesc.DepthStencilState = DepthStencilDesc;
    m_HashCodeDepthStencilState = Utils::Hash64State(&DepthStencilDesc);
}

void RS::DX12::DXGraphicsPSO::SetSampleMask(UINT SampleMask)
{
    m_PSODesc.SampleMask = SampleMask;
    m_HashCodeSampleMask = Utils::Hash64(SampleMask);
}

void RS::DX12::DXGraphicsPSO::SetPrimitiveTopologyType(D3D12_PRIMITIVE_TOPOLOGY_TYPE TopologyType)
{
    RS_ASSERT(TopologyType != D3D12_PRIMITIVE_TOPOLOGY_TYPE_UNDEFINED, "Can't draw with undefined topology");
    m_PSODesc.PrimitiveTopologyType = TopologyType;
    m_HashCodePrimitiveTopologyType = Utils::Hash64State(&TopologyType);
}

void RS::DX12::DXGraphicsPSO::SetDepthTargetFormat(DXGI_FORMAT DSVFormat, UINT MsaaCount, UINT MsaaQuality)
{
    SetRenderTargetFormats(0, nullptr, DSVFormat, MsaaCount, MsaaQuality);
}

void RS::DX12::DXGraphicsPSO::SetRenderTargetFormat(DXGI_FORMAT RTVFormat, DXGI_FORMAT DSVFormat, UINT MsaaCount, UINT MsaaQuality)
{
    SetRenderTargetFormats(1, &RTVFormat, DSVFormat, MsaaCount, MsaaQuality);
}

void RS::DX12::DXGraphicsPSO::SetRenderTargetFormats(UINT NumRTVs, const DXGI_FORMAT* RTVFormats, DXGI_FORMAT DSVFormat, UINT MsaaCount, UINT MsaaQuality)
{
    RS_ASSERT(NumRTVs == 0 || RTVFormats != nullptr, "Null format array conflicts with non-zero length");
    for (UINT i = 0; i < NumRTVs; ++i)
    {
        RS_ASSERT(RTVFormats[i] != DXGI_FORMAT_UNKNOWN);
        m_PSODesc.RTVFormats[i] = RTVFormats[i];
    }
    for (UINT i = NumRTVs; i < m_PSODesc.NumRenderTargets; ++i)
        m_PSODesc.RTVFormats[i] = DXGI_FORMAT_UNKNOWN;
    m_PSODesc.NumRenderTargets = NumRTVs;
    m_PSODesc.DSVFormat = DSVFormat;
    m_PSODesc.SampleDesc.Count = MsaaCount;
    m_PSODesc.SampleDesc.Quality = MsaaQuality;

    m_HashCodeRenderTargetFormats = Utils::Hash64State(&m_PSODesc.RTVFormats[0], 8);
    m_HashCodeRenderTargetFormats = Utils::Hash64(m_PSODesc.NumRenderTargets, m_HashCodeRenderTargetFormats);
    m_HashCodeRenderTargetFormats = Utils::Hash64(m_PSODesc.DSVFormat, m_HashCodeRenderTargetFormats);
    m_HashCodeRenderTargetFormats = Utils::Hash64(m_PSODesc.SampleDesc.Count, m_HashCodeRenderTargetFormats);
    m_HashCodeRenderTargetFormats = Utils::Hash64(m_PSODesc.SampleDesc.Quality, m_HashCodeRenderTargetFormats);

    m_HashCodeDepthTargetFormat = Utils::Hash64(m_PSODesc.DSVFormat, m_HashCodeRenderTargetFormats);
}

void RS::DX12::DXGraphicsPSO::SetInputLayout(UINT NumElements, const D3D12_INPUT_ELEMENT_DESC* pInputElementDescs)
{
    m_PSODesc.InputLayout.NumElements = NumElements;

    if (NumElements > 0)
    {
        D3D12_INPUT_ELEMENT_DESC* NewElements = (D3D12_INPUT_ELEMENT_DESC*)malloc(sizeof(D3D12_INPUT_ELEMENT_DESC) * NumElements);
        memcpy(NewElements, pInputElementDescs, NumElements * sizeof(D3D12_INPUT_ELEMENT_DESC));
        m_InputLayouts.reset((const D3D12_INPUT_ELEMENT_DESC*)NewElements);
    }
    else
        m_InputLayouts = nullptr;

    m_PSODesc.InputLayout.pInputElementDescs = m_InputLayouts.get();
    // Hash the content of each element. The semantic name is a pointer, so hash the string it points to.
    m_HashCodeInputLayout = Utils::Hash64(NumElements);
    for (UINT i = 0; i < NumElements; ++i)
    {
        const D3D12_INPUT_ELEMENT_DESC& element = pInputElementDescs[i];
        m_HashCodeInputLayout = Utils::Hash64(std::string(element.SemanticName ? element.SemanticName : ""), m_HashCodeInputLayout);
        m_HashCodeInputLayout = Utils::Hash64State(&element.SemanticIndex, 6, m_HashCodeInputLayout); // SemanticIndex ... InstanceDataStepRate
    }
}

void RS::DX12::DXGraphicsPSO::SetPrimitiveRestart(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE IBProps)
{
    m_PSODesc.IBStripCutValue = IBProps;
    m_HashCodePrimitiveRestart = Utils::Hash64State(&IBProps);
}

void RS::DX12::DXGraphicsPSO::SetShaderType(ShaderTypeFlag type, DXShader& shader)
{
    RS_ASSERT(Utils::IsPowerOfTwo(type), "Cannot pass in more shader types, only one is allowed!");
    IDxcBlob* pShaderBlob = shader.GetShaderBlob(type);
    SetShaderDescription(shader.GetDescription(), type, pShaderBlob);
    switch (type)
    {
    case ShaderTypeFlag::Pixel: SetPixelShader(pShaderBlob->GetBufferPointer(), pShaderBlob->GetBufferSize()); return;
    case ShaderTypeFlag::Vertex: SetVertexShader(pShaderBlob->GetBufferPointer(), pShaderBlob->GetBufferSize()); return;
    case ShaderTypeFlag::Geometry: SetGeometryShader(pShaderBlob->GetBufferPointer(), pShaderBlob->GetBufferSize()); return;
    case ShaderTypeFlag::Domain: SetDomainShader(pShaderBlob->GetBufferPointer(), pShaderBlob->GetBufferSize()); return;
    case ShaderTypeFlag::Hull: SetHullShader(pShaderBlob->GetBufferPointer(), pShaderBlob->GetBufferSize()); return;
    default:
        RS_ASSERT_ALWAYS("Shader of type '{}' is not supported for DXGraphicsPSO!", type.GetName());
        break;
    }
}

void RS::DX12::DXGraphicsPSO::SetVertexShader(DXShader& shader)
{
    SetShaderType(ShaderTypeFlag::Vertex, shader);
}

void RS::DX12::DXGraphicsPSO::SetPixelShader(DXShader& shader)
{
    SetShaderType(ShaderTypeFlag::Pixel, shader);
}

void RS::DX12::DXGraphicsPSO::SetGeometryShader(DXShader& shader)
{
    SetShaderType(ShaderTypeFlag::Geometry, shader);
}

void RS::DX12::DXGraphicsPSO::SetHullShader(DXShader& shader)
{
    SetShaderType(ShaderTypeFlag::Hull, shader);
}

void RS::DX12::DXGraphicsPSO::SetDomainShader(DXShader& shader)
{
    SetShaderType(ShaderTypeFlag::Domain, shader);
}

ID3D12PipelineState* RS::DX12::DXGraphicsPSO::Finalize(bool detach)
{
    //SetRootSignature(RS::RenderCore::GetCommonRootSignature());

    // Make sure the root signature is finalized first
    m_PSODesc.pRootSignature = m_RootSignature->GetSignature();
    RS_ASSERT(m_PSODesc.pRootSignature != nullptr);

    ValidateHashes();

    m_HashCode = Utils::Hash64State(&m_HashCodeShaders[0], ShaderTypeFlags::COUNT - 1, m_HashCodeRootSignature);
    m_HashCode = Utils::Hash64(m_HashCodeBlendState, m_HashCode);
    m_HashCode = Utils::Hash64(m_HashCodeRasterizerState, m_HashCode);
    m_HashCode = Utils::Hash64(m_HashCodeDepthStencilState, m_HashCode);
    m_HashCode = Utils::Hash64(m_HashCodeDepthTargetFormat, m_HashCode);
    m_HashCode = Utils::Hash64(m_HashCodeInputLayout, m_HashCode);
    m_HashCode = Utils::Hash64(m_HashCodePrimitiveRestart, m_HashCode);
    m_HashCode = Utils::Hash64(m_HashCodePrimitiveTopologyType, m_HashCode);
    m_HashCode = Utils::Hash64(m_HashCodeRenderTargetFormats, m_HashCode);
    m_HashCode = Utils::Hash64(m_HashCodeSampleMask, m_HashCode);

    ID3D12PipelineState** PSORef = nullptr;
    bool firstCompile = false;
    {
        static std::mutex s_HashMapMutex;
        std::lock_guard<std::mutex> CS(s_HashMapMutex);
        auto iter = s_GraphicsPSOHashMap.find(m_HashCode);

        // Reserve space so the next inquiry will find that someone got here first.
        if (iter == s_GraphicsPSOHashMap.end())
        {
            firstCompile = true;
            PSORef = s_GraphicsPSOHashMap[m_HashCode].GetAddressOf();
        }
        else
            PSORef = iter->second.GetAddressOf();
    }

    ID3D12PipelineState* pPSO = nullptr;

    if (firstCompile)
    {
        RS_ASSERT(!(m_PSODesc.DepthStencilState.DepthEnable && m_PSODesc.DSVFormat == DXGI_FORMAT_UNKNOWN),
            "Pipeline '{}' has depth testing enabled but no depth stencil format!", Utils::ToString(m_Name));
        DXCall(DXCore::GetDevice()->CreateGraphicsPipelineState(&m_PSODesc, IID_PPV_ARGS(&pPSO)));
        s_GraphicsPSOHashMap[m_HashCode].Attach(pPSO);
        pPSO->SetName(m_Name);
    }
    else
    {
        while (*PSORef == nullptr)
            std::this_thread::yield();
        pPSO = *PSORef;
    }

    if (!detach)
        m_PSO = pPSO;

    return pPSO;
}

void RS::DX12::DXGraphicsPSO::ResetHashesInternal()
{
    m_HashCodeBlendState = 0u;
    m_HashCodeRasterizerState = 0u;
    m_HashCodeDepthStencilState = 0u;
    m_HashCodeSampleMask = 0u;
    m_HashCodePrimitiveTopologyType = 0u;
    m_HashCodeDepthTargetFormat = 0u;
    m_HashCodeRenderTargetFormats = 0u;
    m_HashCodeInputLayout = 0u;
    m_HashCodePrimitiveRestart = 0u;
}

void RS::DX12::DXGraphicsPSO::ValidateHashesInternal() const
{
    RS_ASSERT(m_HashCodeBlendState != 0u, "Missing Blend State! Did you forget to call SetBlendState?");
    RS_ASSERT(m_HashCodeRasterizerState != 0u, "Missing Rasterizer State! Did you forget to call SetRasterizerState?");
    RS_ASSERT(m_HashCodeDepthStencilState != 0u, "Missing Depth Stencil State! Did you forget to call SetDepthStencilState?");
    RS_ASSERT(m_HashCodeSampleMask != 0u, "Missing Sample Mask! Did you forget to call SetSampleMask?");
    RS_ASSERT(m_HashCodePrimitiveTopologyType != 0u, "Missing Primitive Topology Type! Did you forget to call SetPrimitiveTopologyType?");
    RS_ASSERT(m_HashCodeDepthTargetFormat != 0u, "Missing Depth Target Format! Did you forget to call SetDepthTargetFormat?");
    RS_ASSERT(m_HashCodeRenderTargetFormats != 0u, "Missing Render Target Format! Did you forget to call SetRenderTargetFormat?");
    RS_ASSERT(m_HashCodeInputLayout != 0u, "Missing Input Layout! Did you forget to call SetInputLayout?");
    RS_ASSERT(m_HashCodePrimitiveRestart != 0u, "Missing Primitive Restart! Did you forget to call SetPrimitiveRestart?");
}

RS::DX12::DXComputePSO::DXComputePSO(const wchar_t* Name)
    : DXPSO(Name)
{
    ZeroMemory(&m_PSODesc, sizeof(m_PSODesc));
    m_PSODesc.NodeMask = 1;
}

void RS::DX12::DXComputePSO::SetComputeShader(DXShader& shader)
{
    SetShaderType(ShaderTypeFlag::Compute, shader);
}

ID3D12PipelineState* RS::DX12::DXComputePSO::Finalize(bool detach)
{
    // Make sure the root signature is finalized first
    m_PSODesc.pRootSignature = m_RootSignature->GetSignature();
    RS_ASSERT(m_PSODesc.pRootSignature != nullptr);

    ValidateHashes();

    m_HashCode = Utils::Hash64State(&m_HashCodeShaders[0], ShaderTypeFlags::COUNT - 1, m_HashCodeRootSignature);

    ID3D12PipelineState** PSORef = nullptr;
    bool firstCompile = false;
    {
        static std::mutex s_HashMapMutex;
        std::lock_guard<std::mutex> CS(s_HashMapMutex);
        auto iter = s_ComputePSOHashMap.find(m_HashCode);

        // Reserve space so the next inquiry will find that someone got here first.
        if (iter == s_ComputePSOHashMap.end())
        {
            firstCompile = true;
            PSORef = s_ComputePSOHashMap[m_HashCode].GetAddressOf();
        }
        else
            PSORef = iter->second.GetAddressOf();
    }

    ID3D12PipelineState* pPSO = nullptr;
    if (firstCompile)
    {
        DXCall(DXCore::GetDevice()->CreateComputePipelineState(&m_PSODesc, IID_PPV_ARGS(&pPSO)));
        s_ComputePSOHashMap[m_HashCode].Attach(pPSO);
        pPSO->SetName(m_Name);
    }
    else
    {
        while (*PSORef == nullptr)
            std::this_thread::yield();
        pPSO = *PSORef;
    }

    if (!detach)
        m_PSO = pPSO;

    return pPSO;
}

void RS::DX12::DXComputePSO::ResetHashesInternal()
{
    // Unused
}

void RS::DX12::DXComputePSO::ValidateHashesInternal() const
{
    // Unused
}

void RS::DX12::DXComputePSO::SetShaderType(ShaderTypeFlag type, DXShader& shader)
{
    RS_ASSERT(Utils::IsPowerOfTwo(type), "Cannot pass in more shader types, only one is allowed!");
    IDxcBlob* pShaderBlob = shader.GetShaderBlob(type);
    SetShaderDescription(shader.GetDescription(), type, pShaderBlob);
    switch (type)
    {
    case ShaderTypeFlag::Compute: SetComputeShader(pShaderBlob->GetBufferPointer(), pShaderBlob->GetBufferSize()); return;
    default:
        RS_ASSERT_ALWAYS("Shader of type '{}' is not supported for DXComputePSO!", type.GetName());
        break;
    }
}
