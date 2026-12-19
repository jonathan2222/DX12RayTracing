#include "PreCompiled.h"
#include "DXRenderCore.h"

#include "DX12/Final/DXShader.h"
#include "DX12/Final/DXConversions.h"
#include "Graphics/RenderCore.h"

void RS::DX12::DXRenderCore::Init()
{
    RS_LOG_DEBUG("[DX12] Initializing render core objects.");

    DispatchIndirectCommandSignature[0].Dispatch();
    DispatchIndirectCommandSignature.Finalize();

    DrawIndirectCommandSignature[0].Draw();
    DrawIndirectCommandSignature.Finalize();

    DrawIndexedIndirectCommandSignature[0].DrawIndexed();
    DrawIndexedIndirectCommandSignature.Finalize();

    // Layout expected by Core/GenerateMipsCS.hlsl and other internal compute shaders.
    m_sCommonRootSignature.Reset(4, 3);
    m_sCommonRootSignature[0].InitAsConstants(0, 4);
    m_sCommonRootSignature[1].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 0, 10);
    m_sCommonRootSignature[2].InitAsDescriptorRange(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 0, 10);
    m_sCommonRootSignature[3].InitAsConstantBuffer(1);
    m_sCommonRootSignature.InitStaticSampler(0, ToDXSamplerDesc(RenderCore::SamplerLinearClamp));
    m_sCommonRootSignature.InitStaticSampler(1, ToDXSamplerDesc(RenderCore::SamplerPointBorder));
    m_sCommonRootSignature.InitStaticSampler(2, ToDXSamplerDesc(RenderCore::SamplerLinearBorder));
    m_sCommonRootSignature.Finalize(L"GraphicsCommonRS");

    DXShader generateMipsShader;
    auto CreatePSO = [&](DXComputePSO& pso, const RHI::ShaderDesc& shaderDesc)
        {
            if (!generateMipsShader.Create(shaderDesc))
            {
                RS_LOG_CRITICAL("[DX12] Failed to compile {} for the mip generation!", shaderDesc.path);
                RS_ASSERT_ALWAYS("Failed to compile the mip generation shader!");
                return;
            }
            pso.SetRootSignature(m_sCommonRootSignature);
            pso.SetComputeShader(generateMipsShader);
            pso.Finalize(false);
            generateMipsShader.Release();
        };

    RHI::ShaderDesc shaderDesc{};
    shaderDesc.isInternalPath = true;
    shaderDesc.path = "Core/GenerateMipsCS.hlsl";
    shaderDesc.typeFlags = ShaderTypeFlag::Compute;

    shaderDesc.defines = { };
    CreatePSO(GenerateMipsLinearPSO[0], shaderDesc);
    shaderDesc.defines = { "NON_POWER_OF_TWO 1" };
    CreatePSO(GenerateMipsLinearPSO[1], shaderDesc);
    shaderDesc.defines = { "NON_POWER_OF_TWO 2" };
    CreatePSO(GenerateMipsLinearPSO[2], shaderDesc);
    shaderDesc.defines = { "NON_POWER_OF_TWO 3" };
    CreatePSO(GenerateMipsLinearPSO[3], shaderDesc);

    shaderDesc.defines = { "CONVERT_TO_SRGB" };
    CreatePSO(GenerateMipsGammaPSO[0], shaderDesc);
    shaderDesc.defines = { "CONVERT_TO_SRGB", "NON_POWER_OF_TWO 1" };
    CreatePSO(GenerateMipsGammaPSO[1], shaderDesc);
    shaderDesc.defines = { "CONVERT_TO_SRGB", "NON_POWER_OF_TWO 2" };
    CreatePSO(GenerateMipsGammaPSO[2], shaderDesc);
    shaderDesc.defines = { "CONVERT_TO_SRGB", "NON_POWER_OF_TWO 3" };
    CreatePSO(GenerateMipsGammaPSO[3], shaderDesc);
}

void RS::DX12::DXRenderCore::Destroy()
{
    DispatchIndirectCommandSignature.Destroy();
    DrawIndirectCommandSignature.Destroy();
    DrawIndexedIndirectCommandSignature.Destroy();
}
