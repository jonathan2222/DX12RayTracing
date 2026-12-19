#pragma once

#include "Graphics/RHI/RHIStates.h"

namespace RS
{
	/*
		Commonly used, API agnostic render states. Use them as a starting point when creating pipelines:

			RHI::GraphicsPipelineDesc desc;
			desc.rasterizerState = RenderCore::RasterizerTwoSided;
			desc.blendState = RenderCore::BlendTraditional;

		The engine uses reversed depth (near = 1, far = 0), which is why DepthStateReadWrite uses GreaterEqual.
	*/
	class RenderCore
	{
	public:
		// Fills in the common states. Called by RHI::Device::Create, safe to call more than once.
		static void InitCommonStates();

		inline static RHI::SamplerDesc SamplerLinearWrap;
		inline static RHI::SamplerDesc SamplerLinearClamp;
		inline static RHI::SamplerDesc SamplerPointClamp;
		inline static RHI::SamplerDesc SamplerPointBorder;
		inline static RHI::SamplerDesc SamplerLinearBorder;

		inline static RHI::RasterizerState RasterizerDefault;	// Counter-clockwise
		inline static RHI::RasterizerState RasterizerDefaultMSAA;
		inline static RHI::RasterizerState RasterizerDefaultCW;	// Clockwise winding
		inline static RHI::RasterizerState RasterizerDefaultCWMSAA;
		inline static RHI::RasterizerState RasterizerTwoSided;
		inline static RHI::RasterizerState RasterizerTwoSidedMSAA;

		inline static RHI::DepthStencilState DepthStateDisabled;
		inline static RHI::DepthStencilState DepthStateReadWrite;
		inline static RHI::DepthStencilState DepthStateReadOnly;
		inline static RHI::DepthStencilState DepthStateReadOnlyReversed;
		inline static RHI::DepthStencilState DepthStateTestEqual;

		inline static RHI::BlendState BlendNoColorWrite;
		inline static RHI::BlendState BlendPreMultiplied;
		inline static RHI::BlendState BlendDisable;
		inline static RHI::BlendState BlendTraditional;
		inline static RHI::BlendState BlendAdditive;
		inline static RHI::BlendState BlendTraditionalAdditive;
	};
}
