#pragma once

#include "Graphics/RHI/RHIPipeline.h"

#include "DX12/Final/DXShader.h"
#include "DX12/Final/DXRootSignature.h"
#include "DX12/Final/DXPipelineState.h"
#include "DX12/Final/DXPixelBuffer.h"

namespace RS::DX12
{
	class DXRHIShader : public RHI::Shader
	{
	public:
		explicit DXRHIShader(const RHI::ShaderDesc& desc) : RHI::Shader(desc) {}
		~DXRHIShader() override { m_Shader.Release(); }

		bool Init() { return m_Shader.Create(m_Desc); }

		ShaderTypeFlags GetCompiledStages() const override { return m_Shader.GetTypes(); }
		DXShader& GetDXShader() { return m_Shader; }

	private:
		DXShader m_Shader;
	};

	class DXRHIBindingLayout : public RHI::BindingLayout
	{
	public:
		explicit DXRHIBindingLayout(const RHI::BindingLayoutDesc& desc) : RHI::BindingLayout(desc) {}

		bool Init();
		DXRootSignature& GetRootSignature() { return m_RootSignature; }

	private:
		DXRootSignature m_RootSignature;
	};

	class DXRHIGraphicsPipeline : public RHI::GraphicsPipeline
	{
	public:
		explicit DXRHIGraphicsPipeline(const RHI::GraphicsPipelineDesc& desc);

		bool Init();
		DXGraphicsPSO& GetPSO() { return m_PSO; }
		DXRHIBindingLayout& GetBindingLayout() { return *m_pLayout; }
		D3D12_PRIMITIVE_TOPOLOGY GetDefaultTopology() const { return m_DefaultTopology; }

	private:
		std::wstring m_Name; // DXPSO keeps a pointer to this.
		std::vector<D3D12_INPUT_ELEMENT_DESC> m_InputElements; // Semantic names point into m_Desc.inputLayout.
		DXRHIBindingLayout* m_pLayout = nullptr;
		D3D12_PRIMITIVE_TOPOLOGY m_DefaultTopology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		DXGraphicsPSO m_PSO;
	};

	class DXRHIComputePipeline : public RHI::ComputePipeline
	{
	public:
		explicit DXRHIComputePipeline(const RHI::ComputePipelineDesc& desc);

		bool Init();
		DXComputePSO& GetPSO() { return m_PSO; }
		DXRHIBindingLayout& GetBindingLayout() { return *m_pLayout; }

	private:
		std::wstring m_Name;
		DXRHIBindingLayout* m_pLayout = nullptr;
		DXComputePSO m_PSO;
	};
}
