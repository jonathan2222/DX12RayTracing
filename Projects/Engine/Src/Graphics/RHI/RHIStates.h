#pragma once

#include "Graphics/RHI/RHITypes.h"
#include "Graphics/Color.h"
#include <cfloat>

namespace RS::RHI
{
	// ------------------------------------------------------ Blend ------------------------------------------------------
	enum class Blend : uint32
	{
		Zero, One,
		SrcColor, InvSrcColor,
		SrcAlpha, InvSrcAlpha,
		DestAlpha, InvDestAlpha,
		DestColor, InvDestColor,
		SrcAlphaSat,
		BlendFactor, InvBlendFactor,
		Src1Color, InvSrc1Color,
		Src1Alpha, InvSrc1Alpha
	};

	enum class BlendOp : uint32
	{
		Add, Subtract, RevSubtract, Min, Max
	};

	enum class LogicOp : uint32
	{
		Clear, Set, Copy, CopyInverted, Noop, Invert, And, Nand, Or, Nor, Xor, Equiv, AndReverse, AndInverted, OrReverse, OrInverted
	};

	enum class ColorWriteMask : uint8
	{
		None	= 0,
		Red		= 1,
		Green	= 2,
		Blue	= 4,
		Alpha	= 8,
		All		= Red | Green | Blue | Alpha
	};
	RS_RHI_FLAG_OPERATORS(ColorWriteMask);

	struct BlendState
	{
		static constexpr uint32 MaxRenderTargets = 8;

		struct RenderTarget
		{
			bool enableBlend = false;
			bool enableLogicOp = false;
			Blend srcBlend = Blend::One;
			Blend destBlend = Blend::Zero;
			BlendOp blendOp = BlendOp::Add;
			Blend srcBlendAlpha = Blend::One;
			Blend destBlendAlpha = Blend::Zero;
			BlendOp blendOpAlpha = BlendOp::Add;
			LogicOp logicOp = LogicOp::Noop;
			ColorWriteMask writeMask = ColorWriteMask::All;
		};

		bool enableAlphaToCoverage = false;
		bool enableIndependentBlend = false; // When false, only renderTargets[0] is used for all targets.
		RenderTarget renderTargets[MaxRenderTargets];

		// Sets the same state for all render targets.
		void SetAll(const RenderTarget& target) { for (RenderTarget& rt : renderTargets) rt = target; }
	};

	// --------------------------------------------------- Rasterizer ---------------------------------------------------
	struct RasterizerState
	{
		enum class FillMode : uint32 { Wireframe, Solid };
		enum class CullMode : uint32 { None, Front, Back };
		enum class Winding : uint32 { CW, CCW }; // Which winding is the front face.

		FillMode fillMode = FillMode::Solid;
		CullMode cullMode = CullMode::Back;
		Winding winding = Winding::CCW;
		int32 depthBias = 0;
		float depthBiasClamp = 0.0f;
		float slopeScaledDepthBias = 0.0f;
		bool depthClipEnabled = true;
		bool multisampleEnabled = false;
		bool antialiasedLineEnabled = false;
		uint32 forcedSampleCount = 0u;
		bool conservativeRasterizationEnabled = false;
	};

	// -------------------------------------------------- Depth stencil --------------------------------------------------
	enum class StencilOp : uint32
	{
		Keep, Zero, Replace, IncrementSaturate, DecrementSaturate, Invert, Increment, Decrement
	};

	struct DepthStencilState
	{
		struct StencilFace
		{
			StencilOp failOp = StencilOp::Keep;
			StencilOp depthFailOp = StencilOp::Keep;
			StencilOp passOp = StencilOp::Keep;
			ComparisonFunc func = ComparisonFunc::Always;
		};

		bool depthEnabled = false;
		bool depthWriteEnabled = false;
		ComparisonFunc depthFunc = ComparisonFunc::Always;

		bool stencilEnabled = false;
		uint8 stencilReadMask = 0xFF;
		uint8 stencilWriteMask = 0xFF;
		StencilFace frontFace;
		StencilFace backFace;
	};

	// ----------------------------------------------------- Sampler -----------------------------------------------------
	struct SamplerDesc
	{
		enum class Filter : uint32 { Point, Linear, Anisotropic };
		// How the filtered texels are reduced.
		enum class Reduction : uint32
		{
			Standard,	// Weighted average.
			Comparison,	// Compare against a reference value (shadow maps). Uses comparisonFunc.
			Minimum,	// Minimum of the texels.
			Maximum		// Maximum of the texels.
		};
		enum class AddressMode : uint32 { Wrap, Mirror, Clamp, Border, MirrorOnce };

		Filter minFilter = Filter::Linear;
		Filter magFilter = Filter::Linear;
		Filter mipFilter = Filter::Linear;
		Reduction reduction = Reduction::Standard;
		AddressMode addressU = AddressMode::Wrap;
		AddressMode addressV = AddressMode::Wrap;
		AddressMode addressW = AddressMode::Wrap;
		ComparisonFunc comparisonFunc = ComparisonFunc::LessEqual;
		float mipLODBias = 0.0f;
		uint32 maxAnisotropy = 16;
		float borderColor[4] = { 1.f, 1.f, 1.f, 1.f };
		float minLOD = 0.0f;
		float maxLOD = FLT_MAX;

		void SetFilter(Filter filter) { minFilter = magFilter = mipFilter = filter; }
		void SetAddressMode(AddressMode mode) { addressU = addressV = addressW = mode; }
		void SetBorderColor(float r, float g, float b, float a) { borderColor[0] = r; borderColor[1] = g; borderColor[2] = b; borderColor[3] = a; }

		static SamplerDesc Create(Filter filter, AddressMode addressMode)
		{
			SamplerDesc desc;
			desc.SetFilter(filter);
			desc.SetAddressMode(addressMode);
			return desc;
		}
	};

	// --------------------------------------------------- Input layout ---------------------------------------------------
	enum class InputClassification : uint32
	{
		PerVertex,
		PerInstance
	};

	struct InputElementDesc
	{
		static constexpr uint32 AppendAligned = 0xFFFFFFFF; // Place the element right after the previous one.

		std::string semanticName;
		uint32 semanticIndex = 0;
		Format format = Format::UNKNOWN;
		uint32 inputSlot = 0;
		uint32 alignedByteOffset = AppendAligned;
		InputClassification inputSlotClass = InputClassification::PerVertex;
		uint32 instanceDataStepRate = 0;
	};
}
