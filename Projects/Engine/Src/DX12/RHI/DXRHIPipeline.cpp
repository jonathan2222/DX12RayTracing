#include "PreCompiled.h"
#include "DXRHIPipeline.h"

#include "DX12/Final/DXConversions.h"
#include "DX12/DXFormat.h"

namespace RS::DX12
{
	// =================================================== Binding layout ===================================================
	bool DXRHIBindingLayout::Init()
	{
		const uint32 numParams = (uint32)m_Desc.parameters.size();
		const uint32 numSamplers = (uint32)m_Desc.staticSamplers.size();
		m_RootSignature.Reset(numParams, numSamplers);

		for (uint32 i = 0; i < numParams; ++i)
		{
			const RHI::BindingParameter& param = m_Desc.parameters[i];
			const D3D12_SHADER_VISIBILITY visibility = ToDXShaderVisibility(param.visibility);
			switch (param.type)
			{
			case RHI::BindingType::PushConstants:
				m_RootSignature[i].InitAsConstants(param.shaderRegister, param.num32BitValues, visibility, param.registerSpace);
				break;
			case RHI::BindingType::ConstantBuffer:
				m_RootSignature[i].InitAsConstantBuffer(param.shaderRegister, visibility, param.registerSpace);
				break;
			case RHI::BindingType::ShaderResourceBuffer:
				m_RootSignature[i].InitAsBufferSRV(param.shaderRegister, visibility, param.registerSpace);
				break;
			case RHI::BindingType::UnorderedAccessBuffer:
				m_RootSignature[i].InitAsBufferUAV(param.shaderRegister, visibility, param.registerSpace);
				break;
			case RHI::BindingType::DescriptorTable:
				m_RootSignature[i].InitAsDescriptorTable((UINT)param.ranges.size(), visibility);
				for (uint32 r = 0; r < (uint32)param.ranges.size(); ++r)
				{
					const RHI::DescriptorRange& range = param.ranges[r];
					m_RootSignature[i].SetTableRange(r, ToDXDescriptorRangeType(range.type), range.baseRegister, range.count, range.registerSpace);
				}
				break;
			default:
				RS_LOG_ERROR("[DX12] Binding layout '{}': parameter {} has an unknown type {}.", m_Desc.name, i, (uint32)param.type);
				return false;
			}
		}

		for (const RHI::StaticSampler& sampler : m_Desc.staticSamplers)
			m_RootSignature.InitStaticSampler(ToDXStaticSamplerDesc(sampler.sampler, sampler.shaderRegister, sampler.registerSpace, ToDXShaderVisibility(sampler.visibility)));

		D3D12_ROOT_SIGNATURE_FLAGS flags = m_Desc.allowInputLayout ? D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT : D3D12_ROOT_SIGNATURE_FLAG_NONE;
		if (m_Desc.bindless)
			flags |= D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED;
		m_RootSignature.Finalize(Utils::ToWString(m_Desc.name), flags);
		if (m_RootSignature.GetSignature() == nullptr)
		{
			RS_LOG_ERROR("[DX12] Failed to create root signature for binding layout '{}'.", m_Desc.name);
			return false;
		}
		return true;
	}

	// =================================================== Graphics pipeline ===================================================
	DXRHIGraphicsPipeline::DXRHIGraphicsPipeline(const RHI::GraphicsPipelineDesc& desc)
		: RHI::GraphicsPipeline(desc)
		, m_Name(Utils::ToWString(desc.name))
		, m_PSO(m_Name.c_str())
	{
	}

	static D3D12_PRIMITIVE_TOPOLOGY ToDefaultTopology(RHI::PrimitiveTopologyType type)
	{
		switch (type)
		{
		case RHI::PrimitiveTopologyType::Point:	return D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
		case RHI::PrimitiveTopologyType::Line:	return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
		case RHI::PrimitiveTopologyType::Patch:	return D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST;
		default:								return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		}
	}

	bool DXRHIGraphicsPipeline::Init()
	{
		m_pLayout = static_cast<DXRHIBindingLayout*>(m_Desc.bindingLayout.get());
		m_PSO.SetRootSignature(m_pLayout->GetRootSignature());

		// Stages: everything from 'shader', then the per stage overrides.
		if (m_Desc.shader)
			m_PSO.SetShader(static_cast<DXRHIShader*>(m_Desc.shader.get())->GetDXShader());
		auto setStage = [&](const RHI::Ref<RHI::Shader>& pShader, ShaderTypeFlag stage)
		{
			if (pShader)
				m_PSO.SetShaderType(stage, static_cast<DXRHIShader*>(pShader.get())->GetDXShader());
		};
		setStage(m_Desc.vertexShader, ShaderTypeFlag::Vertex);
		setStage(m_Desc.pixelShader, ShaderTypeFlag::Pixel);
		setStage(m_Desc.geometryShader, ShaderTypeFlag::Geometry);
		setStage(m_Desc.hullShader, ShaderTypeFlag::Hull);
		setStage(m_Desc.domainShader, ShaderTypeFlag::Domain);

		m_PSO.SetBlendState(ToDXBlendDesc(m_Desc.blendState));
		m_PSO.SetRasterizerState(ToDXRasterizerDesc(m_Desc.rasterizerState));
		m_PSO.SetDepthStencilState(ToDXDepthStencilDesc(m_Desc.depthStencilState));
		m_PSO.SetSampleMask(m_Desc.sampleMask);
		m_PSO.SetPrimitiveTopologyType(ToDXPrimitiveTopologyType(m_Desc.primitiveTopologyType));
		m_PSO.SetPrimitiveRestart(ToDXIndexBufferStripCutValue(m_Desc.stripCutValue));
		m_DefaultTopology = ToDefaultTopology(m_Desc.primitiveTopologyType);

		m_InputElements.clear();
		m_InputElements.reserve(m_Desc.inputLayout.size());
		for (const RHI::InputElementDesc& element : m_Desc.inputLayout)
			m_InputElements.push_back(ToDXInputElementDesc(element));
		m_PSO.SetInputLayout((UINT)m_InputElements.size(), m_InputElements.empty() ? nullptr : m_InputElements.data());

		DXGI_FORMAT rtvFormats[RHI::GraphicsPipelineDesc::MaxRenderTargets] = {};
		const uint32 numRTVs = (uint32)m_Desc.renderTargetFormats.size();
		for (uint32 i = 0; i < numRTVs; ++i)
			rtvFormats[i] = ToDXFormat(m_Desc.renderTargetFormats[i]);
		const DXGI_FORMAT dsvFormat = m_Desc.depthStencilFormat != Format::UNKNOWN ? DXPixelBuffer::GetDSVFormat(ToDXFormat(m_Desc.depthStencilFormat)) : DXGI_FORMAT_UNKNOWN;
		m_PSO.SetRenderTargetFormats(numRTVs, rtvFormats, dsvFormat, m_Desc.sampleCount, m_Desc.sampleQuality);

		m_PSO.Finalize();
		if (!m_PSO.IsValid())
		{
			RS_LOG_ERROR("[DX12] Failed to create graphics pipeline '{}'. See the D3D12 debug layer messages above.", m_Desc.name);
			return false;
		}
		return true;
	}

	// =================================================== Compute pipeline ===================================================
	DXRHIComputePipeline::DXRHIComputePipeline(const RHI::ComputePipelineDesc& desc)
		: RHI::ComputePipeline(desc)
		, m_Name(Utils::ToWString(desc.name))
		, m_PSO(m_Name.c_str())
	{
	}

	bool DXRHIComputePipeline::Init()
	{
		m_pLayout = static_cast<DXRHIBindingLayout*>(m_Desc.bindingLayout.get());
		m_PSO.SetRootSignature(m_pLayout->GetRootSignature());
		m_PSO.SetComputeShader(static_cast<DXRHIShader*>(m_Desc.shader.get())->GetDXShader());
		m_PSO.Finalize();
		if (!m_PSO.IsValid())
		{
			RS_LOG_ERROR("[DX12] Failed to create compute pipeline '{}'. See the D3D12 debug layer messages above.", m_Desc.name);
			return false;
		}
		return true;
	}
}
