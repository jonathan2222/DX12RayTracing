#include "TestEnvironment.h"
#include "Graphics/RHI/RHIValidation.h"
#include "Catch2/catch_amalgamated.hpp"

// These tests do not need a GPU. Invalid descriptions log errors on purpose.
using namespace RS::RHI;

TEST_CASE("Mip count", "[RHI][Validation]")
{
	CHECK(Validation::CalculateMipCount(1, 1) == 1);
	CHECK(Validation::CalculateMipCount(2, 2) == 2);
	CHECK(Validation::CalculateMipCount(256, 128) == 9);
	CHECK(Validation::CalculateMipCount(1920, 1080) == 11);
}

TEST_CASE("Buffer descriptions", "[RHI][Validation]")
{
	CHECK(Validation::ValidateBufferDesc(BufferDesc::VertexBuffer("Vertices", 3, 12)));
	CHECK(Validation::ValidateBufferDesc(BufferDesc::StructuredBuffer("Data", 16, 4, true)));

	SECTION("Empty buffer is invalid")
	{
		CHECK_FALSE(Validation::ValidateBufferDesc(BufferDesc::VertexBuffer("Empty", 0, 12)));
	}
	SECTION("Readback buffers cannot be written by shaders")
	{
		BufferDesc desc = BufferDesc::ReadbackBuffer("Readback", 64);
		desc.usage |= BufferUsage::UnorderedAccess;
		CHECK_FALSE(Validation::ValidateBufferDesc(desc));
	}
}

TEST_CASE("Texture descriptions", "[RHI][Validation]")
{
	CHECK(Validation::ValidateTextureDesc(TextureDesc::Texture2D("Tex", 64, 64, RS::Format::RGBA8_UNORM)));
	CHECK(Validation::ValidateTextureDesc(TextureDesc::RenderTarget("RT", 64, 64, RS::Format::RGBA8_UNORM)));
	CHECK(Validation::ValidateTextureDesc(TextureDesc::DepthStencil("Depth", 64, 64, RS::Format::D32_FLOAT)));

	SECTION("Zero size is invalid")
	{
		CHECK_FALSE(Validation::ValidateTextureDesc(TextureDesc::Texture2D("Tex", 0, 64, RS::Format::RGBA8_UNORM)));
	}
	SECTION("A color format cannot be a depth stencil")
	{
		CHECK_FALSE(Validation::ValidateTextureDesc(TextureDesc::DepthStencil("Depth", 64, 64, RS::Format::RGBA8_UNORM)));
	}
}

TEST_CASE("Allowed resource states", "[RHI][Validation]")
{
	BufferDesc vertexBuffer = BufferDesc::VertexBuffer("Vertices", 3, 12);
	CHECK(Validation::IsStateAllowedForBuffer(vertexBuffer, ResourceState::VertexAndConstantBuffer));
	CHECK(Validation::IsStateAllowedForBuffer(vertexBuffer, ResourceState::CopyDest));
	CHECK_FALSE(Validation::IsStateAllowedForBuffer(vertexBuffer, ResourceState::UnorderedAccess));

	TextureDesc texture = TextureDesc::Texture2D("Tex", 4, 4, RS::Format::RGBA8_UNORM);
	CHECK(Validation::IsStateAllowedForTexture(texture, ResourceState::PixelShaderResource));
	CHECK_FALSE(Validation::IsStateAllowedForTexture(texture, ResourceState::RenderTarget));
}

TEST_CASE("Resource state flags", "[RHI]")
{
	ResourceState state = ResourceState::PixelShaderResource | ResourceState::NonPixelShaderResource;
	CHECK(state == ResourceState::ShaderResource);
	CHECK(HasAnyFlag(state, ResourceState::PixelShaderResource));
	CHECK_FALSE(HasAnyFlag(state, ResourceState::RenderTarget));
}
