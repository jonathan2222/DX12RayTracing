#pragma once

#include "Types.h"

namespace RS
{
	enum class Format
	{
		UNKNOWN,

		// 4 Components
		RGBA32_TYPELESS,
		RGBA32_FLOAT,
		RGBA32_UINT,
		RGBA32_SINT,
		RGBA16_TYPELESS,
		RGBA16_FLOAT,
		RGBA16_UNORM,
		RGBA16_UINT,
		RGBA16_SNORM,
		RGBA16_SINT,
		RGB10A2_TYPELESS,
		RGB10A2_UNORM,
		RGB10A2_UINT,
		RGBA8_TYPELESS,
		RGBA8_UNORM,
		RGBA8_UNORM_SRGB,
		RGBA8_UINT,
		RGBA8_SNORM,
		RGBA8_SINT,
		BGRA8_UNORM,
		BGRA8_UNORM_SRGB,

		// 3 Components
		RGB32_TYPELESS,
		RGB32_FLOAT,
		RGB32_UINT,
		RGB32_SINT,
		RG11B10_FLOAT,

		// 2 Components
		RG32_TYPELESS,
		RG32_FLOAT,
		RG32_UINT,
		RG32_SINT,
		RG16_TYPELESS,
		RG16_FLOAT,
		RG16_UNORM,
		RG16_UINT,
		RG16_SNORM,
		RG16_SINT,
		D24_UNORM_S8_UINT,
		D32_FLOAT_S8X24_UINT,
		RG8_TYPELESS,
		RG8_UNORM,
		RG8_UINT,
		RG8_SNORM,
		RG8_SINT,


		// 1 Component
		R32_TYPELESS,
		D32_FLOAT,
		R32_FLOAT,
		R32_UINT,
		R32_SINT,
		R16_TYPELESS,
		R16_FLOAT,
		D16_UNORM,
		R16_UNORM,
		R16_UINT,
		R16_SNORM,
		R16_SINT,
		R8_TYPELESS,
		R8_UNORM,
		R8_UINT,
		R8_SNORM,
		R8_SINT,

		// Block compressed (4x4 pixel blocks)
		BC1_UNORM,
		BC1_UNORM_SRGB,
		BC2_UNORM,
		BC2_UNORM_SRGB,
		BC3_UNORM,
		BC3_UNORM_SRGB,
		BC4_UNORM,
		BC4_SNORM,
		BC5_UNORM,
		BC5_SNORM,
		BC6H_UF16,
		BC6H_SF16,
		BC7_UNORM,
		BC7_UNORM_SRGB,

		COUNT // Keep last. Number of formats.
	};

	enum class FormatType
	{
		TYPELESS,
		UNORM,
		UINT,
		SNORM,
		SINT,
		FLOAT,
		UNORM_SRGB,
		DEPTH_STENCIL
	};

	struct FormatInfo
	{
		uint32 channelCount;
		uint32 bitDepth;
		FormatType formatType;
	};
	uint32 GetChannelCountFromFormat(Format format);

	// Human readable name of the format, for example "RGBA8_UNORM". Never returns null.
	const char* ToString(Format format);

	// Size of one pixel in bits. For block compressed formats this is the average (BC1 = 4, BC7 = 8).
	uint32 GetFormatBitsPerPixel(Format format);

	bool IsDepthFormat(Format format);
	bool HasStencil(Format format);
	bool IsCompressedFormat(Format format);
	bool IsSRGBFormat(Format format);

	// Bytes for one row of 'width' pixels. Block compressed formats count rows of 4x4 blocks.
	uint64 GetFormatRowPitch(Format format, uint32 width);

	FormatInfo GetFormatInfo(Format format);
	Format GetFormat(uint32 channelCount, uint32 bitDepth, FormatType type);
	Format GetFormat(const FormatInfo& info);
}
