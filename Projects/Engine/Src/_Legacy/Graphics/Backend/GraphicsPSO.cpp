#include "PreCompiled.h"
#include "GraphicsPSO.h"

#include "Graphics/RenderCore.h"

#include "DX12/Final/DXPipelineState.h"
#include "DX12/Final/DXConversions.h"
#include "DX12/DXFormat.h"

namespace GraphicsPSO_Internal
{
	static RS::DX12::DXGraphicsPSO* GetDXGraphicsPSO(void* pPSO)
	{
		return reinterpret_cast<RS::DX12::DXGraphicsPSO*>(pPSO);
	}
}
#define pDXGraphicsPSO GraphicsPSO_Internal::GetDXGraphicsPSO(m_pInternalPSO)

RS::GraphicsPSO::GraphicsPSO(const std::string& name)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
	{
		const std::wstring wName(Utils::ToWString(name));
		m_pInternalPSO = new DX12::DXGraphicsPSO(wName.c_str());

		pDXGraphicsPSO->SetRootSignature(RenderCore::GetCommonRootSignature());
	}
}

RS::GraphicsPSO::~GraphicsPSO()
{
	if (m_pInternalPSO)
	{
		delete m_pInternalPSO;
		m_pInternalPSO = nullptr;
	}
}

void RS::GraphicsPSO::SetBlendState(const BlendState& blendState)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetBlendState(DX12::ToDXBlendDesc(blendState));
}

void RS::GraphicsPSO::SetRasterizerState(const RasterizerState& rasterizerState)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetRasterizerState(DX12::ToDXRasterizerDesc(rasterizerState));
}

void RS::GraphicsPSO::SetDepthStencilState(const DepthStencilState& depthStencilState)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetDepthStencilState(DX12::ToDXDepthStencilDesc(depthStencilState));
}

void RS::GraphicsPSO::SetSampleMask(uint sampleMask)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetSampleMask(sampleMask);
}

void RS::GraphicsPSO::SetPrimitiveTopology(PrimitiveTopologyType primitiveTopologyType)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetPrimitiveTopologyType(DX12::ToDXPrimitiveTopologyType(primitiveTopologyType));
}

void RS::GraphicsPSO::SetDepthTargetFormat(Format dsvFormat, uint msaaCount, uint msaaQuality)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetDepthTargetFormat(DX12::ToDXFormat(dsvFormat), msaaCount, msaaQuality);
}

void RS::GraphicsPSO::SetRenderTargetFormat(Format rtvFormat, Format dsvFormat, uint msaaCount, uint msaaQuality)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetRenderTargetFormat(DX12::ToDXFormat(rtvFormat), DX12::ToDXFormat(dsvFormat), msaaCount, msaaQuality);
}

void RS::GraphicsPSO::SetRenderTargetFormats(uint rtvCount, const Format* rtvFormats, Format dsvFormat, uint msaaCount, uint msaaQuality)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
	{
		DXGI_FORMAT dxRTVFormats[8]{};
		for (uint i = 0u; i < rtvCount; ++i) dxRTVFormats[i] = DX12::ToDXFormat(rtvFormats[i]);
			pDXGraphicsPSO->SetRenderTargetFormats(rtvCount, dxRTVFormats, DX12::ToDXFormat(dsvFormat), msaaCount, msaaQuality);
	}
}

void RS::GraphicsPSO::SetInputLayout(const std::vector<RS::InputElementDesc>& inputElementDescs)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
	{
		std::vector<D3D12_INPUT_ELEMENT_DESC> elements(inputElementDescs.size());
		for (uint i = 0u; i < inputElementDescs.size(); ++i)
			elements[i] = DX12::ToDXInputElementDesc(inputElementDescs[i]);
		pDXGraphicsPSO->SetInputLayout(elements.size(), elements.data());
	}
}

void RS::GraphicsPSO::SetPrimitiveRestart(IndexBufferStripCutValue value)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetPrimitiveRestart(DX12::ToDXIndexBufferStripCutValue(value));
}

void RS::GraphicsPSO::SetShader(Shader& shader)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetShader(*reinterpret_cast<DX12::DXShader*>(shader.m_pInternalShader));
}

void RS::GraphicsPSO::SetShaderTypes(ShaderTypeFlag types, Shader& shader)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetShaderTypes(types, *reinterpret_cast<DX12::DXShader*>(shader.m_pInternalShader));
}

void RS::GraphicsPSO::SetVertexShader(Shader& shader)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetVertexShader(*reinterpret_cast<DX12::DXShader*>(shader.m_pInternalShader));
}

void RS::GraphicsPSO::SetPixelShader(Shader& shader)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetPixelShader(*reinterpret_cast<DX12::DXShader*>(shader.m_pInternalShader));
}

void RS::GraphicsPSO::SetGeometryShader(Shader& shader)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetGeometryShader(*reinterpret_cast<DX12::DXShader*>(shader.m_pInternalShader));
}

void RS::GraphicsPSO::SetHullShader(Shader& shader)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetHullShader(*reinterpret_cast<DX12::DXShader*>(shader.m_pInternalShader));
}

void RS::GraphicsPSO::SetDomainShader(Shader& shader)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetDomainShader(*reinterpret_cast<DX12::DXShader*>(shader.m_pInternalShader));
}

void RS::GraphicsPSO::SetShaderType(ShaderTypeFlag type, Shader& shader)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->SetShaderType(type, *reinterpret_cast<DX12::DXShader*>(shader.m_pInternalShader));
}

void RS::GraphicsPSO::Finalize()
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXGraphicsPSO->Finalize();
}

bool RS::GraphicsPSO::IsValid() const
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		return pDXGraphicsPSO->IsValid();
	return false;
}

#undef pDXGraphicsPSO
