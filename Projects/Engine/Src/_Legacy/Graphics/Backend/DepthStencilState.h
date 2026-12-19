#pragma once

#include "Graphics/Backend/BackendDefines.h"

namespace RS
{
	struct DepthStencilState
	{
		enum class WriteMask
		{
			Zero,
			All
		};

		enum class StencilOperation
		{
			Keep,
			Zero,
			Replace,
			IncrementStat,
			DecrementStat,
			Invert,
			Increment,
			Decrement
		};

		struct Depth
		{
			bool enabled = false;
			WriteMask writeMask = WriteMask::Zero;
			RS::ComparisonFunc func = RS::ComparisonFunc::Always;
		} depth;

		struct Stencil
		{
			struct OperationDesc
			{
				StencilOperation failOperation = StencilOperation::Keep;
				StencilOperation depthFailOperation = StencilOperation::Keep;
				StencilOperation passOperation = StencilOperation::Keep;
				RS::ComparisonFunc func = RS::ComparisonFunc::Always;
			};

			bool enabled = false;
			uint8 readMask = 0xFF;
			uint8 writeMask = 0xFF;
			OperationDesc frontFaceOperation;
			OperationDesc backFaceOperation;
		} stencil;
	};
}