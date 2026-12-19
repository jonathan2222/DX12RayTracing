#pragma once

#include "Graphics/Color.h"
#include "Graphics/Backend/BackendDefines.h"

namespace RS
{
	namespace DX12
	{
		class DXSamplerDesc;
	}

	struct Sampler
	{
		enum class Filter
		{
			None,
			Point,
			Linear
		};
		enum class FilterFunc
		{
			None,
			Comparison, // Compare the result to the comparison value.
			Minimum, // Fetch minimum of the texels. Texels are weighted, a texel with a weight of 0 is ignored.
			Maximum // Fetch maximum of the texels. Texels are weighted, a texel with a weight of 0 is ignored.
		};

		enum class AddressMode
		{
			Wrap,
			Mirror,
			Clamp,
			Border,
			MirrorOnce
		};

		bool useAnisotropic = true;		// When true, min, mag and mip filters should be set to None.
		Filter minFilter = Filter::None;
		Filter magFilter = Filter::None;
		Filter mipFilter = Filter::None;
		FilterFunc filterFunc = FilterFunc::None;

		AddressMode addressModeU = AddressMode::Wrap;
		AddressMode addressModeV = AddressMode::Wrap;
		AddressMode addressModeW = AddressMode::Wrap;

		ComparisonFunc comparisonFunc = ComparisonFunc::LessEqual;

		float mipLODBias = 0.0f;
		uint maxAnisotropy = 16;
		Color32 borderColor = Color::WHITE;
		float minLOD = 0.0f;
		float maxLOD = FLT_MAX;

		void SetAddressMode(AddressMode addressMode);
		void SetFilter(Filter filter);

		void Create();

	private:
		friend class DX12::DXSamplerDesc;
		uint64 m_Resource = 0u;
	};
}
