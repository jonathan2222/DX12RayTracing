#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

using RS::Format;

TEST_CASE("Format sizes", "[Format]")
{
	CHECK(RS::GetFormatBitsPerPixel(Format::RGBA8_UNORM) == 32);
	CHECK(RS::GetFormatBitsPerPixel(Format::RGBA32_FLOAT) == 128);
	CHECK(RS::GetFormatBitsPerPixel(Format::R8_UNORM) == 8);
	CHECK(RS::GetFormatBitsPerPixel(Format::BC1_UNORM) == 4);
	CHECK(RS::GetFormatBitsPerPixel(Format::BC7_UNORM) == 8);
}

TEST_CASE("Format row pitch", "[Format]")
{
	CHECK(RS::GetFormatRowPitch(Format::RGBA8_UNORM, 10) == 40);
	CHECK(RS::GetFormatRowPitch(Format::R32_FLOAT, 3) == 12);
	// Block compressed: one row of 4x4 blocks. 10 pixels -> 3 blocks.
	CHECK(RS::GetFormatRowPitch(Format::BC1_UNORM, 10) == 3 * 8);
	CHECK(RS::GetFormatRowPitch(Format::BC7_UNORM, 4) == 16);
}

TEST_CASE("Format categories", "[Format]")
{
	CHECK(RS::IsDepthFormat(Format::D32_FLOAT));
	CHECK(RS::IsDepthFormat(Format::D24_UNORM_S8_UINT));
	CHECK_FALSE(RS::IsDepthFormat(Format::RGBA8_UNORM));

	CHECK(RS::HasStencil(Format::D24_UNORM_S8_UINT));
	CHECK_FALSE(RS::HasStencil(Format::D32_FLOAT));

	CHECK(RS::IsCompressedFormat(Format::BC3_UNORM));
	CHECK_FALSE(RS::IsCompressedFormat(Format::RGBA8_UNORM));

	CHECK(RS::IsSRGBFormat(Format::RGBA8_UNORM_SRGB));
	CHECK_FALSE(RS::IsSRGBFormat(Format::RGBA8_UNORM));
}

TEST_CASE("Format names", "[Format]")
{
	CHECK(std::string(RS::ToString(Format::RGBA8_UNORM)) == "RGBA8_UNORM");
	CHECK(std::string(RS::ToString(Format::D32_FLOAT)) == "D32_FLOAT");
}

TEST_CASE("Format info round trip", "[Format]")
{
	const Format formats[] = { Format::RGBA8_UNORM, Format::RGBA32_FLOAT, Format::RG16_FLOAT, Format::R32_UINT };
	for (Format format : formats)
	{
		INFO("Format: " << RS::ToString(format));
		CHECK(RS::GetFormat(RS::GetFormatInfo(format)) == format);
	}
}
