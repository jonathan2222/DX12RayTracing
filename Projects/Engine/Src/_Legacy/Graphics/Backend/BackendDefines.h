#pragma once

namespace RS
{
	enum class ComparisonFunc
	{
		Never,
		Less,
		Equal,
		LessEqual,
		Greater,
		NotEqual,
		GreaterEqual,
		Always
	};

	enum class PrimitiveTopologyType
	{
		Undefined,
		Point,
		Line,
		Triangle,
		Patch
	};

	enum class IndexBufferStripCutValue
	{
		ValueDisabled,
		Value0xFFFF,
		Value0xFFFFFFFF
	};
}