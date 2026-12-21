#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Graphics/RenderCore.h"

#include <d3d12.h>
#include <wrl/client.h>

// These tests run on the GPU with the debug layer on (Debug builds). Run only them with: UnitTests.exe [gpu]
using namespace RS::RHI;

namespace
{
	// Reads a GPU buffer back to the CPU.
	std::vector<uint32> ReadBuffer(Device& device, Buffer& buffer)
	{
		Ref<Buffer> pReadback = device.CreateBuffer(BufferDesc::ReadbackBuffer("Test Readback", buffer.GetSize()));
		REQUIRE(pReadback);

		auto pContext = device.BeginCommandContext("Test ReadBuffer");
		pContext->CopyBuffer(*pReadback, buffer);
		pContext->Finish(true);

		std::vector<uint32> result(buffer.GetSize() / sizeof(uint32));
		const void* pData = pReadback->Map();
		REQUIRE(pData);
		memcpy(result.data(), pData, buffer.GetSize());
		pReadback->Unmap();
		return result;
	}

	// Reads the pixel at (x, y) of an RGBA8 texture.
	uint32 ReadPixel(Device& device, Texture& texture, uint32 x, uint32 y)
	{
		const uint64 maxRowPitch = 256 * ((texture.GetWidth() * 4 + 255) / 256);
		Ref<Buffer> pReadback = device.CreateBuffer(BufferDesc::ReadbackBuffer("Test Pixel Readback", maxRowPitch * texture.GetHeight()));
		REQUIRE(pReadback);

		auto pContext = device.BeginCommandContext("Test ReadPixel");
		const uint64 rowPitch = pContext->ReadbackTexture(*pReadback, texture);
		pContext->Finish(true);

		const uint8* pData = (const uint8*)pReadback->Map();
		REQUIRE(pData);
		uint32 pixel = 0;
		memcpy(&pixel, pData + y * rowPitch + x * 4, sizeof(pixel));
		pReadback->Unmap();
		return pixel;
	}

	constexpr uint32 ToRGBA8(uint8 r, uint8 g, uint8 b, uint8 a) { return r | (g << 8) | (b << 16) | ((uint32)a << 24); }
}

TEST_CASE("Buffer initial data reaches the GPU", "[gpu]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	const std::vector<uint32> data = { 1, 2, 3, 4, 5, 6, 7, 8 };
	Ref<Buffer> pBuffer = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Test Buffer", data.size(), sizeof(uint32)), data.data());
	REQUIRE(pBuffer);

	CHECK(ReadBuffer(*pDevice, *pBuffer) == data);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("UpdateBuffer and FillBuffer", "[gpu]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	Ref<Buffer> pBuffer = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Test Buffer", 4, sizeof(uint32)));
	REQUIRE(pBuffer);

	const uint32 values[2] = { 10, 20 };
	auto pContext = pDevice->BeginCommandContext("Test Update");
	pContext->FillBuffer(*pBuffer, 0, 7, 4 * sizeof(uint32));		// 7 7 7 7
	pContext->UpdateBuffer(*pBuffer, 4, values, sizeof(values));	// 7 10 20 7
	pContext->Finish(true);

	CHECK(ReadBuffer(*pDevice, *pBuffer) == std::vector<uint32>{ 7, 10, 20, 7 });
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Texture initial data reaches the GPU", "[gpu]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	const uint32 pixels[4] = { ToRGBA8(255, 0, 0, 255), ToRGBA8(0, 255, 0, 255), ToRGBA8(0, 0, 255, 255), ToRGBA8(1, 2, 3, 4) };
	Ref<Texture> pTexture = pDevice->CreateTexture2D("Test Texture", 2, 2, RS::Format::RGBA8_UNORM, pixels);
	REQUIRE(pTexture);

	CHECK(ReadPixel(*pDevice, *pTexture, 0, 0) == pixels[0]);
	CHECK(ReadPixel(*pDevice, *pTexture, 1, 0) == pixels[1]);
	CHECK(ReadPixel(*pDevice, *pTexture, 0, 1) == pixels[2]);
	CHECK(ReadPixel(*pDevice, *pTexture, 1, 1) == pixels[3]);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Clear a render target", "[gpu]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	Ref<Texture> pTarget = pDevice->CreateTexture(TextureDesc::RenderTarget("Test Target", 4, 4, RS::Format::RGBA8_UNORM, ClearValue::Color(0.f, 1.f, 0.f, 1.f)));
	REQUIRE(pTarget);

	auto pContext = pDevice->BeginCommandContext("Test Clear");
	pContext->ClearColor(*pTarget);
	pContext->Finish();

	CHECK(ReadPixel(*pDevice, *pTarget, 2, 3) == ToRGBA8(0, 255, 0, 255));
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Draw a triangle", "[gpu]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	BindingLayoutDesc layoutDesc;
	layoutDesc.name = "Test Triangle Layout";
	layoutDesc.parameters = { BindingParameter::ConstantBuffer(0) };
	Ref<BindingLayout> pLayout = pDevice->CreateBindingLayout(layoutDesc);
	REQUIRE(pLayout);

	ShaderDesc shaderDesc;
	shaderDesc.path = "Tests/FullscreenTriangle.hlsl";
	shaderDesc.isInternalPath = true;
	shaderDesc.typeFlags = RS::ShaderTypeFlag::Vertex | RS::ShaderTypeFlag::Pixel;

	GraphicsPipelineDesc pipelineDesc;
	pipelineDesc.name = "Test Triangle Pipeline";
	pipelineDesc.shader = pDevice->CreateShader(shaderDesc);
	pipelineDesc.bindingLayout = pLayout;
	pipelineDesc.depthStencilState = RS::RenderCore::DepthStateDisabled;
	pipelineDesc.blendState = RS::RenderCore::BlendDisable;
	pipelineDesc.renderTargetFormats = { RS::Format::RGBA8_UNORM };
	Ref<GraphicsPipeline> pPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
	REQUIRE(pPipeline);

	Ref<Texture> pTarget = pDevice->CreateTexture(TextureDesc::RenderTarget("Test Target", 8, 8, RS::Format::RGBA8_UNORM));
	REQUIRE(pTarget);

	auto pContext = pDevice->BeginCommandContext("Test Triangle");
	pContext->SetRenderTarget(pTarget.get());
	pContext->ClearColor(*pTarget);
	pContext->SetViewportAndScissor(0, 0, 8, 8);
	pContext->SetPipeline(*pPipeline);
	const float red[4] = { 1.f, 0.f, 0.f, 1.f };
	pContext->SetDynamicConstantBuffer(0, sizeof(red), red);
	pContext->Draw(3);
	pContext->Finish();

	CHECK(ReadPixel(*pDevice, *pTarget, 0, 0) == ToRGBA8(255, 0, 0, 255));
	CHECK(ReadPixel(*pDevice, *pTarget, 7, 7) == ToRGBA8(255, 0, 0, 255));
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Compute shader writes a buffer", "[gpu]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	BindingLayoutDesc layoutDesc;
	layoutDesc.name = "Test Compute Layout";
	layoutDesc.parameters = { BindingParameter::ConstantBuffer(0), BindingParameter::BufferUAV(0) };
	Ref<BindingLayout> pLayout = pDevice->CreateBindingLayout(layoutDesc);
	REQUIRE(pLayout);

	ShaderDesc shaderDesc;
	shaderDesc.path = "Tests/WriteIndices.hlsl";
	shaderDesc.isInternalPath = true;
	shaderDesc.typeFlags = RS::ShaderTypeFlag::Compute;

	ComputePipelineDesc pipelineDesc;
	pipelineDesc.name = "Test Compute Pipeline";
	pipelineDesc.shader = pDevice->CreateShader(shaderDesc);
	pipelineDesc.bindingLayout = pLayout;
	Ref<ComputePipeline> pPipeline = pDevice->CreateComputePipeline(pipelineDesc);
	REQUIRE(pPipeline);

	const uint32 count = 100;
	Ref<Buffer> pOutput = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Test Output", count, sizeof(uint32), true));
	REQUIRE(pOutput);

	auto pContext = pDevice->BeginCommandContext("Test Compute");
	pContext->SetPipeline(*pPipeline);
	const uint32 constants[2] = { count, 3 };
	pContext->SetDynamicConstantBuffer(0, sizeof(constants), constants);
	pContext->SetBufferUAV(1, *pOutput);
	pContext->Dispatch1D(count, 64);
	pContext->Finish();

	std::vector<uint32> result = ReadBuffer(*pDevice, *pOutput);
	for (uint32 i = 0; i < count; ++i)
		CHECK(result[i] == i * 3);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Resource tracker follows resource lifetimes", "[gpu]")
{
	REQUIRE_TEST_DEVICE(pDevice);

	const uint32 before = ResourceTracker::GetLiveCount();
	Ref<Buffer> pBuffer = pDevice->CreateBuffer(BufferDesc::RawBuffer("Test Tracked Buffer", 64));
	REQUIRE(pBuffer);
	CHECK(ResourceTracker::GetLiveCount() == before + 1);
	CHECK(ResourceTracker::GetSnapshot().back().name == "Test Tracked Buffer");

	pBuffer.reset();
	CHECK(ResourceTracker::GetLiveCount() == before);
}

TEST_CASE("Invalid creation returns null and logs an error", "[gpu]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	CHECK(pDevice->CreateBuffer(BufferDesc::VertexBuffer("Empty", 0, 12)) == nullptr);
	CHECK(errors.GetCount() > 0);
}

// Hidden, because no GPU test can run after it in the same process. Run it alone with: UnitTests.exe [devicelost]
TEST_CASE("A lost device is reported once, with the unfinished work", "[.][gpu][devicelost]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	static std::vector<std::string> s_Reports;
	RS::Logger::AddListener([](const std::string& message, spdlog::level::level_enum)
		{
			if (message.find("The GPU device was lost") != std::string::npos)
				s_Reports.push_back(message);
		});

	Ref<Buffer> pSource = pDevice->CreateBuffer(BufferDesc::RawBuffer("Lost Source", 1024));
	Ref<Buffer> pReadback = pDevice->CreateBuffer(BufferDesc::ReadbackBuffer("Lost Readback", 1024));
	REQUIRE((pSource && pReadback));
	CHECK_FALSE(pDevice->IsLost());
	auto pContext = pDevice->BeginCommandContext("Lost Copy");
	pContext->CopyBuffer(*pReadback, *pSource);
	pContext->Finish(false);

	Microsoft::WRL::ComPtr<ID3D12Device5> pNative;
	REQUIRE(SUCCEEDED(((IUnknown*)pDevice->GetNativeDevice())->QueryInterface(IID_PPV_ARGS(&pNative))));
	pNative->RemoveDevice();

	pDevice->WaitForIdle(); // Must not hang.
	CHECK(pDevice->IsLost());
	CHECK_FALSE(pDevice->CreateBuffer(BufferDesc::RawBuffer("After Loss", 1024)));
	REQUIRE(s_Reports.size() == 1);
	CHECK(s_Reports[0].find("DEVICE_REMOVED") != std::string::npos);
	CHECK(s_Reports[0].find("'Lost Copy'") != std::string::npos);
}
