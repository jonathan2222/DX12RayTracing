#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Graphics/RHI/RHIShaderPreprocessor.h"
#include "Graphics/RHI/RHIValidation.h"

// ShaderBindings (Graphics/RHI/RHIShaderBindings.h) and the .rshader preprocessor. The [gpu] tests run the shaders in
// Assets/Shaders/Tests/Bindings*.rshader. Run only them with: UnitTests.exe [ShaderBindings]
using namespace RS::RHI;

namespace
{
	enum { GFX_TEST_ADD = 1000 };
	constexpr float GFX_TEST_SCALE = 1.5f;
	enum class TestMode : int32 { Negative = -3 };
	constexpr TestMode GFX_TEST_MODE = TestMode::Negative;

	struct TestComputeBindings : public ShaderBindings
	{
		RSE_BUFFER_BINDING(items);
		RSE_BUFFER_RW_BINDING(output);
		RSE_TEXTURE_BINDING(colors);
		RSE_SCALAR_CONSTANT_BINDING(GFX_TEST_ADD);
		RSE_SCALAR_BINDING(uint32, count);
		RSE_SCALAR_BINDING(float, multiplier);
	};

	struct PackingBindings : public ShaderBindings
	{
		RSE_BUFFER_RW_BINDING(result);
		RSE_SCALAR_BINDING(float, a);
		RSE_SCALAR_BINDING(glm::vec3, b);
		RSE_SCALAR_BINDING(float, c);
		RSE_SCALAR_BINDING(glm::mat4, m);
		RSE_SCALAR_BINDING(bool, flag);
		RSE_SCALAR_BINDING(glm::uvec2, u);
	};

	struct ConstantBindings : public ShaderBindings
	{
		int notABinding = 5;
		RSE_SCALAR_CONSTANT_BINDING(GFX_TEST_SCALE);
		RSE_SCALAR_CONSTANT_BINDING(GFX_TEST_MODE);
		RSE_TEXTURE_RW_BINDING(target);
	};

	struct Item
	{
		uint32 value;
		float scale;
	};

	bool Preprocess(const std::string& source, const ShaderBindingLayout* pLayout, std::string& output, std::string& error)
	{
		return ShaderPreprocessor::Process(source, "Test.rshader", pLayout, output, error);
	}
}

TEST_CASE("Bindings layout is recorded from the struct", "[RHI][ShaderBindings]")
{
	const ShaderBindingLayout& layout = ShaderBindingLayout::Get<TestComputeBindings>();
	CHECK(layout.GetName() == "TestComputeBindings");
	REQUIRE(layout.GetEntries().size() == 6);
	CHECK(&layout == &ShaderBindingLayout::Get<TestComputeBindings>()); // Cached.

	const ShaderBindingEntry* pItems = layout.Find("items");
	const ShaderBindingEntry* pOutput = layout.Find("output");
	const ShaderBindingEntry* pColors = layout.Find("colors");
	const ShaderBindingEntry* pAdd = layout.Find("GFX_TEST_ADD");
	const ShaderBindingEntry* pCount = layout.Find("count");
	const ShaderBindingEntry* pMultiplier = layout.Find("multiplier");
	REQUIRE((pItems && pOutput && pColors && pAdd && pCount && pMultiplier));

	CHECK(pItems->kind == ShaderBindingKind::Buffer);
	CHECK(pOutput->kind == ShaderBindingKind::RWBuffer);
	CHECK(pColors->kind == ShaderBindingKind::Texture);
	CHECK(pAdd->kind == ShaderBindingKind::Constant);
	CHECK(pAdd->constantType == "uint");
	CHECK(pAdd->constantValue == "1000u");
	CHECK(pCount->kind == ShaderBindingKind::Scalar);
	CHECK(pCount->scalarType == ShaderScalarType::UInt);
	CHECK(pMultiplier->scalarType == ShaderScalarType::Float);

	CHECK(pItems->memberOffset == offsetof(TestComputeBindings, items));
	CHECK(pMultiplier->memberOffset == offsetof(TestComputeBindings, multiplier));

	CHECK(pItems->cbufferOffset == 0);
	CHECK(pOutput->cbufferOffset == 4);
	CHECK(pColors->cbufferOffset == 8);
	CHECK(pCount->cbufferOffset == 12);
	CHECK(pMultiplier->cbufferOffset == 16);
	CHECK(layout.GetConstantBufferSize() == 32);
}

TEST_CASE("Bindings constants and plain members", "[RHI][ShaderBindings]")
{
	const ShaderBindingLayout& layout = ShaderBindingLayout::Get<ConstantBindings>();
	REQUIRE(layout.GetEntries().size() == 3); // notABinding is not sent to the shader.

	const ShaderBindingEntry* pScale = layout.Find("GFX_TEST_SCALE");
	const ShaderBindingEntry* pMode = layout.Find("GFX_TEST_MODE");
	REQUIRE((pScale && pMode));
	CHECK(pScale->constantType == "float");
	CHECK(pScale->constantValue == "1.500000f");
	CHECK(pMode->constantType == "int");
	CHECK(pMode->constantValue == "-3");

	ConstantBindings bindings;
	CHECK(bindings.notABinding == 5);
	const std::string hlsl = layout.GenerateHLSLDeclarations();
	CHECK(hlsl.find("static const float GFX_TEST_SCALE = 1.500000f;") != std::string::npos);
	CHECK(hlsl.find("static const int GFX_TEST_MODE = -3;") != std::string::npos);
	CHECK(hlsl.find("uint RS_Index_target;") != std::string::npos);
}

TEST_CASE("Bindings follow the HLSL packing rules", "[RHI][ShaderBindings]")
{
	const ShaderBindingLayout& layout = ShaderBindingLayout::Get<PackingBindings>();
	CHECK(layout.Find("result")->cbufferOffset == 0);
	CHECK(layout.Find("a")->cbufferOffset == 4);
	CHECK(layout.Find("b")->cbufferOffset == 16);	// A float3 at 8 would cross the 16 byte row.
	CHECK(layout.Find("c")->cbufferOffset == 28);
	CHECK(layout.Find("m")->cbufferOffset == 32);	// Matrices start a new row.
	CHECK(layout.Find("flag")->cbufferOffset == 96);
	CHECK(layout.Find("u")->cbufferOffset == 100);
	CHECK(layout.GetConstantBufferSize() == 112);

	PackingBindings bindings;
	bindings.a = 1.f;
	bindings.flag = true;
	glm::mat4 m(1.f);
	m[3] = glm::vec4(5.f, 6.f, 7.f, 1.f); // Translation, column major.
	bindings.m = m;

	std::vector<uint8> data(layout.GetConstantBufferSize());
	CHECK(layout.Pack(&bindings, data.data(), 0xDEADBEEF) == 1); // 'result' is not set.

	uint32 missing = 0;
	memcpy(&missing, data.data(), 4);
	CHECK(missing == 0xDEADBEEF);
	uint32 flag = 0;
	memcpy(&flag, data.data() + 96, 4);
	CHECK(flag == 1);
	float row0[4] = {};
	memcpy(row0, data.data() + 32, sizeof(row0));
	CHECK(row0[3] == 5.f); // Transposed: the translation is in the last column of the first row.
}

TEST_CASE("Bindings type names", "[RHI][ShaderBindings]")
{
	using RS::RHI::Detail::CleanTypeName;
	CHECK(CleanTypeName("struct Foo") == "Foo");
	CHECK(CleanTypeName("struct RS::Game::Foo") == "Foo");
	CHECK(CleanTypeName("struct `anonymous namespace'::Foo") == "Foo");
	CHECK(CleanTypeName("class NS::Foo<NS::Bar>") == "Foo<NS::Bar>");
}

TEST_CASE("rshader preprocessing", "[RHI][ShaderBindings]")
{
	const ShaderBindingLayout& layout = ShaderBindingLayout::Get<TestComputeBindings>();
	std::string output;
	std::string error;

	SECTION("A valid block generates accessors and keeps line numbers")
	{
		const std::string source =
			"// bindings TestComputeBindings { in a comment }\n"	// 1
			"struct Item { uint value; };\n"						// 2
			"bindings TestComputeBindings\n"						// 3
			"{\n"													// 4
			"    StructuredBuffer<Item> items; // a comment\n"		// 5
			"    RWStructuredBuffer< uint > output;\n"				// 6
			"}\n"													// 7
			"void ComputeMain() {}\n";								// 8
		REQUIRE(Preprocess(source, &layout, output, error));
		CHECK(error.empty());
		CHECK(output.find("cbuffer RS_Bindings : register(b0, space0)") != std::string::npos);
		CHECK(output.find("static const uint GFX_TEST_ADD = 1000u;") != std::string::npos);
		CHECK(output.find("SamplerState LinearClampSampler") != std::string::npos);
		CHECK(output.find("StructuredBuffer<Item> RS_Get_items()") != std::string::npos);
		CHECK(output.find("RWStructuredBuffer< uint > RS_Get_output()") != std::string::npos);
		CHECK(output.find("Texture2D<float4> RS_Get_colors()") != std::string::npos); // Default type.
		CHECK(output.find("#define items RS_Get_items()") != std::string::npos);
		CHECK(output.find("#line 7 \"Test.rshader\"") != std::string::npos);
		CHECK(output.find("void ComputeMain() {}") != std::string::npos);
		CHECK(output.find("struct Item { uint value; };") < output.find("RS_Get_items()")); // The accessors come after the user types.
	}

	SECTION("A file without a block gets default types at the top")
	{
		REQUIRE(Preprocess("void ComputeMain() {}\n", &layout, output, error));
		CHECK(output.find("ByteAddressBuffer RS_Get_items()") != std::string::npos);
		CHECK(output.find("RWByteAddressBuffer RS_Get_output()") != std::string::npos);
		CHECK(output.find("#line 1 \"Test.rshader\"") != std::string::npos);
	}

	SECTION("A file without bindings only gets the samplers")
	{
		REQUIRE(Preprocess("float4 PixelMain() : SV_Target { return 0; }\n", nullptr, output, error));
		CHECK(output.find("PointClampSampler") != std::string::npos);
		CHECK(output.find("RS_Bindings") == std::string::npos);
	}

	SECTION("Errors")
	{
		auto ExpectError = [&](const std::string& source, const ShaderBindingLayout* pLayout, const std::string& expected)
			{
				INFO(source);
				CHECK_FALSE(Preprocess(source, pLayout, output, error));
				INFO(error);
				CHECK(error.find(expected) != std::string::npos);
			};

		ExpectError("bindings TestComputeBindings { Texture2D items; }", &layout, "is a texture but the C++ struct");
		ExpectError("bindings TestComputeBindings { StructuredBuffer<uint> output; }", &layout, "is read only but the C++ struct");
		ExpectError("bindings TestComputeBindings { RWTexture2D<float4> colors; }", &layout, "is read/write but the C++ struct");
		ExpectError("bindings TestComputeBindings { Texture2D missing; }", &layout, "'missing' is not in the C++ struct");
		ExpectError("bindings TestComputeBindings { float count; }", &layout, "is a scalar in the C++ struct");
		ExpectError("bindings TestComputeBindings { Texture2D colors : register(t0); }", &layout, "do not give registers");
		ExpectError("bindings TestComputeBindings { Texture2D colors; Texture2D colors; }", &layout, "declared twice");
		ExpectError("bindings TestComputeBindings { Texture2D colors }", &layout, "missing ';'");
		ExpectError("bindings OtherBindings { }", &layout, "is compiled with the C++ struct 'TestComputeBindings'");
		ExpectError("bindings TestComputeBindings { }", nullptr, "ShaderDesc::bindings is not set");
		ExpectError("bindings TestComputeBindings { }\nbindings TestComputeBindings { }", &layout, "a second bindings block");
		ExpectError("\n\nbindings TestComputeBindings { SamplerState colors; }", &layout, "Test.rshader(3): error:");
	}
}

TEST_CASE("Views of buffers and textures", "[RHI][ShaderBindings]")
{
	BufferDesc buffer = BufferDesc::StructuredBuffer("Items", 10, 8, true);

	BufferViewDesc view;
	CHECK(Validation::ResolveBufferViewDesc(buffer, view));
	CHECK(view.stride == 8);
	CHECK(view.elementCount == 10);

	view = {};
	view.firstElement = 4;
	CHECK(Validation::ResolveBufferViewDesc(buffer, view));
	CHECK(view.elementCount == 6);

	view = {};
	view.type = BufferViewType::Raw;
	CHECK(Validation::ResolveBufferViewDesc(buffer, view));
	CHECK(view.elementCount == 20);

	view = {};
	view.firstElement = 8;
	view.elementCount = 3;
	CHECK_FALSE(Validation::ResolveBufferViewDesc(buffer, view));

	view = {};
	view.type = BufferViewType::Typed;
	CHECK_FALSE(Validation::ResolveBufferViewDesc(buffer, view)); // No format.

	BufferDesc readOnly = BufferDesc::StructuredBuffer("Read only", 10, 8, false);
	view = {};
	view.writable = true;
	CHECK_FALSE(Validation::ResolveBufferViewDesc(readOnly, view));

	TextureDesc texture = TextureDesc::Texture2D("Tex", 64, 64, RS::Format::RGBA8_UNORM, TextureUsage::ShaderResource | TextureUsage::UnorderedAccess, 4);
	TextureViewDesc textureView;
	CHECK(Validation::ResolveTextureViewDesc(texture, textureView));
	CHECK(textureView.mipCount == 4);
	CHECK(textureView.sliceCount == 1);
	CHECK(textureView.format == RS::Format::RGBA8_UNORM);

	textureView = {};
	textureView.writable = true;
	textureView.firstMip = 2;
	CHECK(Validation::ResolveTextureViewDesc(texture, textureView));
	CHECK(textureView.mipCount == 1);

	textureView = {};
	textureView.writable = true;
	textureView.mipCount = 2;
	CHECK_FALSE(Validation::ResolveTextureViewDesc(texture, textureView));
}

// ===================================================== GPU =====================================================
namespace
{
	std::vector<uint32> ReadBack(Device& device, Buffer& buffer)
	{
		Ref<Buffer> pReadback = device.CreateBuffer(BufferDesc::ReadbackBuffer("Test Readback", buffer.GetSize()));
		REQUIRE(pReadback);
		auto pContext = device.BeginCommandContext("Test Readback");
		pContext->CopyBuffer(*pReadback, buffer);
		pContext->Finish(true);

		std::vector<uint32> result(buffer.GetSize() / sizeof(uint32));
		const void* pData = pReadback->Map();
		REQUIRE(pData);
		memcpy(result.data(), pData, buffer.GetSize());
		pReadback->Unmap();
		return result;
	}

	Ref<ComputePipeline> CreateBindingsPipeline(Device& device, const std::string& path, const ShaderBindingLayout& layout)
	{
		ShaderDesc shaderDesc;
		shaderDesc.path = path;
		shaderDesc.isInternalPath = true;
		shaderDesc.typeFlags = RS::ShaderTypeFlag::Compute;
		shaderDesc.bindings = &layout;

		ComputePipelineDesc pipelineDesc;
		pipelineDesc.name = "Test " + path;
		pipelineDesc.shader = device.CreateShader(shaderDesc);
		REQUIRE(pipelineDesc.shader);
		return device.CreateComputePipeline(pipelineDesc); // No binding layout: the device uses its bindless layout.
	}
}

TEST_CASE("Compute shader with ShaderBindings", "[gpu][ShaderBindings]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	if (!pDevice->GetCapabilities().supportsBindlessResources)
		SKIP("The GPU has no bindless support.");

	Ref<ComputePipeline> pPipeline = CreateBindingsPipeline(*pDevice, "Tests/Bindings.rshader", ShaderBindingLayout::Get<TestComputeBindings>());
	REQUIRE(pPipeline);
	CHECK(pPipeline->GetDesc().bindingLayout == pDevice->GetBindlessBindingLayout());

	const uint32 count = 100;
	std::vector<Item> items(count);
	for (uint32 i = 0; i < count; ++i)
		items[i] = { i, 2.f };
	Ref<Buffer> pItems = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Test Items", count, sizeof(Item)), items.data());
	Ref<Buffer> pOutput = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Test Output", count, sizeof(uint32), true));
	const uint32 pixels[2] = { 10, 20 }; // Red channel of an RGBA8 texture.
	Ref<Texture> pColors = pDevice->CreateTexture2D("Test Colors", 2, 1, RS::Format::RGBA8_UNORM, pixels);
	REQUIRE((pItems && pOutput && pColors));

	SECTION("All resources set")
	{
		Test::ErrorLogCounter errors;
		TestComputeBindings bindings;
		bindings.items = pItems;
		bindings.output = pOutput;
		bindings.colors = pColors;
		bindings.count = count;
		bindings.multiplier = 3.f;

		auto pContext = pDevice->BeginCommandContext("Test Bindings");
		pContext->SetPipeline(*pPipeline);
		pContext->SetBindings(bindings);
		pContext->Dispatch1D(count, 64);
		pContext->Finish();

		std::vector<uint32> result = ReadBack(*pDevice, *pOutput);
		for (uint32 i = 0; i < count; ++i)
			CHECK(result[i] == i * 6 + GFX_TEST_ADD + pixels[i % 2]);
		CHECK(errors.GetCount() == 0);
	}

	SECTION("A view of a part of a buffer")
	{
		Test::ErrorLogCounter errors;
		BufferViewDesc viewDesc;
		viewDesc.firstElement = 50;
		Ref<BufferView> pView = pDevice->CreateBufferView(pItems, viewDesc);
		REQUIRE(pView);
		CHECK(pView->GetDesc().elementCount == 50);

		TestComputeBindings bindings;
		bindings.items = pView;
		bindings.output = pOutput;
		bindings.colors = pColors;
		bindings.count = 50;
		bindings.multiplier = 1.f;

		auto pContext = pDevice->BeginCommandContext("Test Bindings View");
		pContext->SetPipeline(*pPipeline);
		pContext->SetBindings(bindings);
		pContext->Dispatch1D(50, 64);
		pContext->Finish();

		std::vector<uint32> result = ReadBack(*pDevice, *pOutput);
		for (uint32 i = 0; i < 50; ++i)
			CHECK(result[i] == (50 + i) * 2 + GFX_TEST_ADD + pixels[i % 2]);
		CHECK(errors.GetCount() == 0);
	}

	SECTION("A missing resource reads zeros and is reported")
	{
		Test::ErrorLogCounter errors;
		TestComputeBindings bindings;
		bindings.items = pItems;
		bindings.output = pOutput;
		bindings.count = count;
		bindings.multiplier = 1.f;

		auto pContext = pDevice->BeginCommandContext("Test Bindings Missing");
		pContext->SetPipeline(*pPipeline);
		pContext->SetBindings(bindings);
		pContext->Dispatch1D(count, 64);
		pContext->Finish();

		std::vector<uint32> result = ReadBack(*pDevice, *pOutput);
		for (uint32 i = 0; i < count; ++i)
			CHECK(result[i] == i * 2 + GFX_TEST_ADD);
		CHECK(errors.GetCount() == 1);
	}
}

TEST_CASE("ShaderBindings constant buffer packing on the GPU", "[gpu][ShaderBindings]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	if (!pDevice->GetCapabilities().supportsBindlessResources)
		SKIP("The GPU has no bindless support.");
	Test::ErrorLogCounter errors;

	Ref<ComputePipeline> pPipeline = CreateBindingsPipeline(*pDevice, "Tests/BindingsPacking.rshader", ShaderBindingLayout::Get<PackingBindings>());
	REQUIRE(pPipeline);
	Ref<Buffer> pResult = pDevice->CreateBuffer(BufferDesc::RawBuffer("Test Packing Result", 64, true));
	REQUIRE(pResult);

	glm::mat4 m(1.f);
	m[0][1] = 2.f; // Column 0, row 1.
	m[3] = glm::vec4(10.f, 20.f, 30.f, 1.f);
	const glm::vec4 expected = m * glm::vec4(1, 2, 3, 4);

	PackingBindings bindings;
	bindings.result = pResult;
	bindings.a = 1.25f;
	bindings.b = glm::vec3(2.f, 3.f, 4.f);
	bindings.c = 5.5f;
	bindings.m = m;
	bindings.flag = true;
	bindings.u = glm::uvec2(11, 12);

	auto pContext = pDevice->BeginCommandContext("Test Bindings Packing");
	pContext->SetPipeline(*pPipeline);
	pContext->SetBindings(bindings);
	pContext->Dispatch(1);
	pContext->Finish();

	const std::vector<uint32> result = ReadBack(*pDevice, *pResult);
	auto AsFloat = [&](uint32 index) { float f; memcpy(&f, &result[index], 4); return f; };
	CHECK(AsFloat(0) == 1.25f);
	CHECK(AsFloat(1) == 2.f);
	CHECK(AsFloat(2) == 3.f);
	CHECK(AsFloat(3) == 4.f);
	CHECK(AsFloat(4) == 5.5f);
	CHECK(AsFloat(8) == expected.x);
	CHECK(AsFloat(9) == expected.y);
	CHECK(AsFloat(10) == expected.z);
	CHECK(AsFloat(11) == expected.w);
	CHECK(result[12] == 7);
	CHECK(result[13] == 11);
	CHECK(result[14] == 12);
	CHECK(errors.GetCount() == 0);
}
