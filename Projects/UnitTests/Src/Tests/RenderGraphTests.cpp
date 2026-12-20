#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Render/RenderGraph.h"
#include "Render/Renderer.h"
#include "Core/Console.h"

#include <vector>

/*
	Tests for the render graph: culling, dependencies, barriers recorded from the declared accesses, transient resources
	from the pool, custom passes, final states, and passes on the compute and copy queues with the waits between them.
	Passes record with explicit state tracking, so a test with no logged error also checks that every resource a command
	used was declared with the right state.
	Run them with: UnitTests.exe [rendergraph]
*/
using namespace RS;

namespace
{
	RHI::TextureDesc SmallTarget(const std::string& name, float r, float g, float b)
	{
		return RHI::TextureDesc::RenderTarget(name, 4, 4, Format::RGBA8_UNORM, RHI::ClearValue::Color(r, g, b, 1.f));
	}

	// The first pixel of a 4x4 RGBA8 texture, read back with a graph pass.
	struct Readback
	{
		RHI::Ref<RHI::Buffer> pBuffer;

		explicit Readback(RHI::Device& device)
		{
			pBuffer = device.CreateBuffer(RHI::BufferDesc::ReadbackBuffer("Graph Test Readback", 4096));
			REQUIRE(pBuffer);
		}

		void AddPass(RenderGraph& graph, RGTexture texture)
		{
			RHI::Ref<RHI::Buffer> pReadback = pBuffer;
			graph.AddPass("Readback", RGQueue::Graphics,
				[&](RGBuilder& builder)
				{
					builder.Read(texture, RHI::ResourceState::CopySource);
					builder.Write(pReadback, RHI::ResourceState::CopyDest);
					builder.SideEffect();
				},
				[texture, pReadback](RGContext& ctx) { ctx->ReadbackTexture(*pReadback, ctx.Get(texture)); });
		}

		uint32 FirstPixel()
		{
			const uint32* pData = (const uint32*)pBuffer->Map();
			REQUIRE(pData);
			const uint32 value = pData[0];
			pBuffer->Unmap();
			return value;
		}
	};

	void ExecuteAndWait(RenderGraph& graph, RGResourcePool& pool)
	{
		std::unique_ptr<RHI::CommandContext> pContext = graph.Execute(pool, "Graph Test");
		REQUIRE(pContext);
		pContext->Finish(true);
		pool.ReleaseAll();
	}

	const nlohmann::json& FindPass(const nlohmann::json& graph, const std::string& name)
	{
		for (const nlohmann::json& pass : graph["passes"])
			if (pass["name"] == name)
				return pass;
		FAIL("No pass named " << name);
		static nlohmann::json none;
		return none;
	}

	constexpr uint32 Red = 0xFF0000FF;		// RGBA8 (1, 0, 0, 1) as a little endian uint32.
	constexpr uint32 Green = 0xFF00FF00;
}

TEST_CASE("Render graph culls passes whose results are not used", "[rendergraph]")
{
	RenderGraph graph;
	RHI::TextureDesc desc = RHI::TextureDesc::RenderTarget("Transient", 4, 4, Format::RGBA8_UNORM);

	RGTexture used, unused;
	graph.AddPass("Writes used", RGQueue::Graphics, [&](RGBuilder& b) { used = b.WriteRenderTarget(b.Create(desc)); }, {});
	graph.AddPass("Writes unused", RGQueue::Graphics, [&](RGBuilder& b) { unused = b.WriteRenderTarget(b.Create(desc)); }, {});
	graph.AddPass("Reads used", RGQueue::Graphics, [&](RGBuilder& b) { b.Read(used); b.SideEffect(); }, {});
	graph.AddPass("Nothing reads me", RGQueue::Graphics, [&](RGBuilder& b) { b.Read(unused); }, {});
	graph.AddCustomPass("Custom", [](RHI::CommandContext&) {});
	graph.Compile();

	const nlohmann::json json = graph.ToJson();
	CHECK(FindPass(json, "Writes used")["culled"] == false);
	CHECK(FindPass(json, "Reads used")["culled"] == false);
	CHECK(FindPass(json, "Writes unused")["culled"] == true);
	CHECK(FindPass(json, "Nothing reads me")["culled"] == true);
	CHECK(FindPass(json, "Custom")["culled"] == false);
	CHECK(FindPass(json, "Reads used")["dependsOn"] == nlohmann::json::array({ "Writes used" }));
}

TEST_CASE("Render graph passes that write imported resources are kept", "[gpu][rendergraph]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	RHI::Ref<RHI::Texture> pTarget = pDevice->CreateTexture(SmallTarget("Graph Imported", 1.f, 0.f, 0.f));
	REQUIRE(pTarget);

	RenderGraph graph;
	graph.AddPass("Writes imported", RGQueue::Graphics, [&](RGBuilder& b) { b.Write(pTarget, RHI::ResourceState::RenderTarget); }, {});
	graph.Compile();
	CHECK(FindPass(graph.ToJson(), "Writes imported")["culled"] == false);
}

TEST_CASE("Render graph records the barriers between passes", "[gpu][rendergraph]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	RGResourcePool pool;
	Readback readback(*pDevice);

	RenderGraph graph;
	struct ClearData { RGTexture target; };
	const ClearData& clear = graph.AddPass<ClearData>("Clear", RGQueue::Graphics,
		[&](RGBuilder& b, ClearData& data) { data.target = b.WriteRenderTarget(b.Create(SmallTarget("Graph Transient", 1.f, 0.f, 0.f))); },
		[](const ClearData& data, RGContext& ctx) { ctx->ClearColor(ctx.Get(data.target)); });
	readback.AddPass(graph, clear.target);
	ExecuteAndWait(graph, pool);

	CHECK(readback.FirstPixel() == Red);
	const nlohmann::json json = graph.ToJson();
	const nlohmann::json& barriers = FindPass(json, "Readback")["barriers"];
	REQUIRE(barriers.size() == 1);
	CHECK(barriers[0]["before"] == "RenderTarget");
	CHECK(barriers[0]["after"] == "CopySource");
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Render graph reuses transient resources between frames", "[gpu][rendergraph]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	RGResourcePool pool;

	std::vector<RHI::Texture*> frames[2];
	for (uint32 frame = 0; frame < 2; ++frame)
	{
		RenderGraph graph;
		for (uint32 i = 0; i < 2; ++i)
		{
			struct Data { RGTexture target; };
			graph.AddPass<Data>("Clear", RGQueue::Graphics,
				[&](RGBuilder& b, Data& data)
				{
					data.target = b.WriteRenderTarget(b.Create(SmallTarget("Graph Pooled", 0.f, 1.f, 0.f)));
					b.SideEffect();
				},
				[&frames, frame](const Data& data, RGContext& ctx) { frames[frame].push_back(&ctx.Get(data.target)); });
		}
		pool.BeginFrame();
		ExecuteAndWait(graph, pool);
	}

	REQUIRE(frames[0].size() == 2);
	REQUIRE(frames[1].size() == 2);
	CHECK(frames[0][0] != frames[0][1]);		// Used in the same frame: two textures.
	CHECK(frames[1] == frames[0]);				// The next frame gets the same ones back.
	CHECK(pool.GetTextureCount() == 2);

	// Unused for long enough: released.
	for (uint32 i = 0; i < 3; ++i)
		pool.BeginFrame(1);
	CHECK(pool.GetTextureCount() == 0);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Render graph continues from the states a custom pass leaves", "[gpu][rendergraph]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	RGResourcePool pool;
	Readback readback(*pDevice);
	RHI::Ref<RHI::Texture> pTarget = pDevice->CreateTexture(SmallTarget("Graph Custom Target", 0.f, 1.f, 0.f));
	REQUIRE(pTarget);

	RenderGraph graph;
	const RGTexture target = graph.Import(pTarget);
	graph.AddPass("Clear red", RGQueue::Graphics, [&](RGBuilder& b) { b.WriteRenderTarget(target); },
		[target](RGContext& ctx)
		{
			const float red[4] = { 1.f, 0.f, 0.f, 1.f };
			ctx->ClearColor(ctx.Get(target), red);
		});
	// Automatic tracking: clears to the texture's clear value (green) and leaves it as a shader resource.
	graph.AddCustomPass("Custom", [pTarget](RHI::CommandContext& context)
		{
			context.ClearColor(*pTarget);
			context.Transition(*pTarget, RHI::ResourceState::PixelShaderResource);
		},
		[&](RGBuilder& b) { b.Write(target, RHI::ResourceState::RenderTarget); });
	readback.AddPass(graph, target);
	graph.SetFinalState(target, RHI::ResourceState::Common);
	ExecuteAndWait(graph, pool);

	CHECK(readback.FirstPixel() == Green);
	const nlohmann::json json = graph.ToJson();
	const nlohmann::json& barriers = FindPass(json, "Readback")["barriers"];
	REQUIRE(barriers.size() == 1);
	CHECK(barriers[0]["before"] == "PixelShaderResource");
	CHECK(json["finalBarriers"].size() == 1);
	CHECK(pTarget->GetCurrentState() == RHI::ResourceState::Common);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Render graph reports resources a pass did not declare", "[gpu][rendergraph]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	RHI::Ref<RHI::Texture> pTarget = pDevice->CreateTexture(SmallTarget("Graph Undeclared", 0.f, 0.f, 1.f));
	REQUIRE(pTarget);
	RGResourcePool pool;
	Test::ErrorLogCounter errors;

	RenderGraph graph;
	graph.AddPass("Undeclared", RGQueue::Graphics, [](RGBuilder& b) { b.SideEffect(); },
		[pTarget](RGContext& ctx) { ctx->ClearColor(*pTarget); });
	ExecuteAndWait(graph, pool);
	CHECK(errors.GetCount() > 0);
}

TEST_CASE("Renderer runs the frame's graph and dumps it", "[gpu][renderer][rendergraph]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	RendererDesc desc;
	Renderer::Get()->Init(desc);
	Renderer* pRenderer = Renderer::Get();

	RHI::Ref<RHI::Texture> pTarget = pDevice->CreateTexture(SmallTarget("Renderer Graph Target", 1.f, 0.f, 0.f));
	REQUIRE(pTarget);
	Readback readback(*pDevice);

	pRenderer->RequestGraphDump();
	RenderGraph& graph = pRenderer->GetGraph();
	const RGTexture target = graph.Import(pTarget);
	graph.AddPass("Clear", RGQueue::Graphics, [&](RGBuilder& b) { b.WriteRenderTarget(target); },
		[target](RGContext& ctx) { ctx->ClearColor(ctx.Get(target)); });
	readback.AddPass(graph, target);
	pRenderer->SubmitFrame();
	pRenderer->Flush();

	CHECK(readback.FirstPixel() == Red);
	nlohmann::json json;
	CHECK(pRenderer->GetLastGraph(json) == 1);
	CHECK(json["passes"].size() == 2);
	CHECK(FindPass(json, "Clear")["culled"] == false);
	CHECK(Console::Get()->GetVariable("r.asyncCompute") != nullptr);
	CHECK(Console::Get()->GetVariable("r.copyQueue") != nullptr);

	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}

// ================================================== Queues ==================================================

namespace
{
	RHI::Ref<RHI::ComputePipeline> CreateWriteIndicesPipeline(RHI::Device& device)
	{
		RHI::BindingLayoutDesc layoutDesc;
		layoutDesc.name = "Graph Test Compute Layout";
		layoutDesc.parameters = { RHI::BindingParameter::ConstantBuffer(0), RHI::BindingParameter::BufferUAV(0) };

		RHI::ShaderDesc shaderDesc;
		shaderDesc.path = "Tests/WriteIndices.hlsl"; // output[i] = i * multiplier
		shaderDesc.isInternalPath = true;
		shaderDesc.typeFlags = RS::ShaderTypeFlag::Compute;

		RHI::ComputePipelineDesc pipelineDesc;
		pipelineDesc.name = "Graph Test Compute Pipeline";
		pipelineDesc.shader = device.CreateShader(shaderDesc);
		pipelineDesc.bindingLayout = device.CreateBindingLayout(layoutDesc);
		return device.CreateComputePipeline(pipelineDesc);
	}

	// A pass that writes output[i] = i * multiplier.
	RGBuffer AddWriteIndicesPass(RenderGraph& graph, const std::string& name, RGQueue queue, const RHI::Ref<RHI::ComputePipeline>& pPipeline,
		RGBuffer output, uint32 count, uint32 multiplier)
	{
		graph.AddPass(name, queue, [&](RGBuilder& b) { b.Write(output); },
			[=](RGContext& ctx)
			{
				ctx->SetPipeline(*pPipeline);
				const uint32 constants[2] = { count, multiplier };
				ctx->SetDynamicConstantBuffer(0, sizeof(constants), constants);
				ctx->SetBufferUAV(1, ctx.Get(output));
				ctx->Dispatch1D(count, 64);
			});
		return output;
	}

	const nlohmann::json* FindBatch(const nlohmann::json& graph, const std::string& queue, const std::string& passName)
	{
		for (const nlohmann::json& batch : graph["batches"])
			if (batch["queue"] == queue)
				for (const nlohmann::json& pass : batch["passes"])
					if (pass == passName)
						return &batch;
		return nullptr;
	}

	bool WaitsOn(const nlohmann::json& batch, const std::string& queue)
	{
		for (const nlohmann::json& wait : batch["waits"])
			if (wait["queue"] == queue)
				return true;
		return false;
	}
}

TEST_CASE("Render graph runs passes on the async compute and copy queues", "[gpu][rendergraph][queues]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	RHI::Ref<RHI::ComputePipeline> pPipeline = CreateWriteIndicesPipeline(*pDevice);
	REQUIRE(pPipeline);

	const uint32 count = 16 * 1024;
	const uint64 size = count * sizeof(uint32);
	RHI::Ref<RHI::Buffer> pReadback = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer("Graph Queue Readback", size));
	REQUIRE(pReadback);

	for (const bool queuesOn : { true, false })
	{
		CAPTURE(queuesOn);
		RGResourcePool pool;
		RenderGraph graph;
		RGBuffer values;
		graph.AddPass("Create", RGQueue::Graphics, [&](RGBuilder& b) { values = b.Create(RHI::BufferDesc::StructuredBuffer("Graph Queue Values", count, sizeof(uint32), true)); }, {});
		AddWriteIndicesPass(graph, "Compute", RGQueue::AsyncCompute, pPipeline, values, count, 3);
		graph.AddPass("Copy", RGQueue::Copy,
			[&](RGBuilder& b)
			{
				b.Read(values, RHI::ResourceState::CopySource);
				b.Write(pReadback, RHI::ResourceState::CopyDest);
			},
			[values, pReadback, size](RGContext& ctx) { ctx->CopyBufferRegion(*pReadback, 0, ctx.Get(values), 0, size); });

		RGSettings settings;
		settings.asyncCompute = queuesOn;
		settings.copyQueue = queuesOn;
		std::unique_ptr<RHI::CommandContext> pContext = graph.Execute(pool, "Graph Queue Test", settings);
		REQUIRE(pContext);
		pContext->Finish(true); // Its queue waited for the others, so the copy is done too.

		const uint32* pData = (const uint32*)pReadback->Map();
		REQUIRE(pData);
		bool allMatch = true;
		for (uint32 i = 0; i < count; ++i)
			allMatch &= pData[i] == i * 3;
		pReadback->Unmap();
		CHECK(allMatch);

		const nlohmann::json json = graph.ToJson();
		CHECK(json["settings"]["asyncCompute"] == queuesOn);
		CHECK(FindPass(json, "Compute")["ranOn"] == (queuesOn ? "Compute" : "Graphics"));
		CHECK(FindPass(json, "Copy")["ranOn"] == (queuesOn ? "Copy" : "Graphics"));
		CHECK(FindPass(json, "Create")["culled"] == true); // Declares only; nothing it writes is read.
		if (queuesOn)
		{
			const nlohmann::json* pCompute = FindBatch(json, "Compute", "Compute");
			const nlohmann::json* pCopy = FindBatch(json, "Copy", "Copy");
			REQUIRE(pCompute);
			REQUIRE(pCopy);
			CHECK(WaitsOn(*pCompute, "Graphics"));	// After the graphics work of earlier frames.
			CHECK(WaitsOn(*pCopy, "Compute"));		// Reads what the compute pass wrote.
			// The returned graphics batch waits for the copy queue (and through it for the compute queue).
			CHECK(WaitsOn(json["batches"].back(), "Copy"));
			CHECK(json["batches"].back()["queue"] == "Graphics");
		}
		else
		{
			for (const nlohmann::json& batch : json["batches"])
				CHECK(batch["queue"] == "Graphics");
		}
	}
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Render graph records barriers the compute queue cannot record on the graphics queue", "[gpu][rendergraph][queues]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	RHI::Ref<RHI::ComputePipeline> pPipeline = CreateWriteIndicesPipeline(*pDevice);
	REQUIRE(pPipeline);
	RGResourcePool pool;
	Readback readback(*pDevice);

	RenderGraph graph;
	struct ClearData { RGTexture target; };
	const ClearData& clear = graph.AddPass<ClearData>("Clear", RGQueue::Graphics,
		[&](RGBuilder& b, ClearData& data) { data.target = b.WriteRenderTarget(b.Create(SmallTarget("Graph Handoff Target", 1.f, 0.f, 0.f))); },
		[](const ClearData& data, RGContext& ctx) { ctx->ClearColor(ctx.Get(data.target)); });
	// Reads the render target on the compute queue: RenderTarget -> NonPixelShaderResource must happen on graphics.
	struct ComputeData { RGBuffer values; };
	graph.AddPass<ComputeData>("Compute reads", RGQueue::AsyncCompute,
		[&](RGBuilder& b, ComputeData& data)
		{
			b.Read(clear.target);
			data.values = b.Write(b.Create(RHI::BufferDesc::StructuredBuffer("Graph Handoff Values", 64, sizeof(uint32), true)));
			b.SideEffect();
		},
		[pPipeline](const ComputeData& data, RGContext& ctx)
		{
			ctx->SetPipeline(*pPipeline);
			const uint32 constants[2] = { 64, 1 };
			ctx->SetDynamicConstantBuffer(0, sizeof(constants), constants);
			ctx->SetBufferUAV(1, ctx.Get(data.values));
			ctx->Dispatch1D(64, 64);
		});
	readback.AddPass(graph, clear.target);
	ExecuteAndWait(graph, pool);

	CHECK(readback.FirstPixel() == Red);
	const nlohmann::json json = graph.ToJson();
	const nlohmann::json& compute = FindPass(json, "Compute reads");
	CHECK(compute["ranOn"] == "Compute");
	bool handoff = false;
	for (const nlohmann::json& barrier : compute["barriers"])
		if (barrier["resource"] == "Graph Handoff Target")
		{
			handoff = true;
			CHECK(barrier["queue"] == "Graphics");
			CHECK(barrier["before"] == "RenderTarget");
			CHECK(barrier["after"] == "NonPixelShaderResource");
		}
	CHECK(handoff);
	const nlohmann::json* pComputeBatch = FindBatch(json, "Compute", "Compute reads");
	REQUIRE(pComputeBatch);
	CHECK(WaitsOn(*pComputeBatch, "Graphics"));
	// The readback changes the state of a texture the compute queue read: it waits for the compute queue first.
	const nlohmann::json* pReadbackBatch = FindBatch(json, "Graphics", "Readback");
	REQUIRE(pReadbackBatch);
	CHECK(WaitsOn(*pReadbackBatch, "Compute"));
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Render graph runs passes with states their queue cannot use on the graphics queue", "[gpu][rendergraph][queues]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	RenderGraph graph;
	graph.AddPass("Draws on compute", RGQueue::AsyncCompute,
		[&](RGBuilder& b) { b.WriteRenderTarget(b.Create(SmallTarget("Graph Wrong Queue", 0.f, 0.f, 1.f))); b.SideEffect(); }, {});
	CHECK(errors.GetCount() == 1);
	CHECK(FindPass(graph.ToJson(), "Draws on compute")["queue"] == "Graphics");
}
