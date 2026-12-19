#pragma once

namespace RS
{
	struct RasterizerState
	{
		enum class FillMode
		{
			Wireframe,
			Solid
		};

		enum class CullMode
		{
			None,
			Front,
			Back
		};

		enum class Winding
		{
			CW,
			CCW
		};

		FillMode fillMode = FillMode::Solid;
		CullMode cullMode = CullMode::Back;
		Winding winding = Winding::CCW;
		int32 depthBias = 0.0f;
		float depthBiasClamp = 0.0f;
		float slopeScaledDepthBias = 0.0f;
		bool depthClipEnabled = true;
		bool multisampleEnabled = false;
		bool antialiasedLineEnabled = false;
		uint32 forcedSampleCount = 0u;
		bool conservativeRasterizationModeOn = false;
	};
}