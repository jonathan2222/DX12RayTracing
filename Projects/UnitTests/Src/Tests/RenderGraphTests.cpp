#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Render/RenderGraph.h"
#include "Render/Renderer.h"

#include <vector>

/*
	Tests for the render graph: culling, dependencies, barriers recorded from the declared accesses, transient resources
	from the pool, custom passes and final states. Passes record with explicit state tracking, so a test with no logged
	error also checks that every resource a command used was declared with the right state.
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

	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}
