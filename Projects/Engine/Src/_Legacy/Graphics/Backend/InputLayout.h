#pragma once

#include "Core/Format.h"

namespace RS
{
	enum class InputClassification
	{
		PerVertex,
		PerInstance
	};

	struct InputElementDesc
	{
		const char* semanticName;
		uint semanticIndex;
		Format format;
		uint inputSlot;
		uint alignedByteOffset;
		InputClassification inputSlotClass;
		uint instanceDataStepRate;
	};
}