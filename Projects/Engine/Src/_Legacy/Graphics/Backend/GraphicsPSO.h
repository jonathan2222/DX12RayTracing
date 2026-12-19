#pragma once

#include <string>

#include "Core/Format.h"

#include "Graphics/Backend/RasterizerState.h"
#include "Graphics/Backend/DepthStencilState.h"
#include "Graphics/Backend/BlendState.h"
#include "Graphics/Backend/Shader.h"
#include "Graphics/Backend/InputLayout.h"

namespace RS
{
	class GraphicsPSO
	{
	public:
		GraphicsPSO(const std::string& name = "Unnamed Graphics PSO");
		~GraphicsPSO();

		// TODO: SetRootSignature should not be needed, instead we will use a global root signature. One for Graphics, one for compute etc.
		//		Internally the root signature should be set when creating the pso object.

		void SetBlendState(const BlendState& blendState);
		void SetRasterizerState(const RasterizerState& rasterizerState);
		void SetDepthStencilState(const DepthStencilState& depthStencilState);
		void SetSampleMask(uint sampleMask);
		void SetPrimitiveTopology(PrimitiveTopologyType primitiveTopologyType);
		void SetDepthTargetFormat(Format dsvFormat, uint msaaCount = 1, uint msaaQuality = 0);
		void SetRenderTargetFormat(Format rtvFormat, Format dsvFormat, uint msaaCount = 1, uint msaaQuality = 0);
		void SetRenderTargetFormats(uint rtvCount, const Format* rtvFormats, Format dsvFormat, uint msaaCount = 1, uint msaaQuality = 0);
		void SetInputLayout(const std::vector<RS::InputElementDesc>& inputElementDescs);
		void SetPrimitiveRestart(IndexBufferStripCutValue value);

		void SetShader(Shader& shader);
		void SetShaderTypes(ShaderTypeFlag types, Shader& shader);
		void SetVertexShader(Shader& shader);
		void SetPixelShader(Shader& shader);
		void SetGeometryShader(Shader& shader);
		void SetHullShader(Shader& shader);
		void SetDomainShader(Shader& shader);
		void SetShaderType(ShaderTypeFlag type, Shader& shader);

		void Finalize();

		bool IsValid() const;

		void* GetInternalPSO() { return m_pInternalPSO; }

	private:
		void* m_pInternalPSO = nullptr;
	};
}