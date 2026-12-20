#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Render/Renderer.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

/*
	Tests for the Renderer: frames handed from the game thread to the render thread, the order of commands and passes,
	pacing (the game thread is at most one frame ahead) and single threaded mode. No window, so nothing is presented.
	Run them with: UnitTests.exe [renderer]
*/
using namespace RS;

namespace
{
	// Initializes the renderer for one test and releases it at the end, even when a check fails.
	struct ScopedRenderer
	{
		explicit ScopedRenderer(bool singleThreaded)
		{
			RendererDesc desc;
			desc.singleThreaded = singleThreaded;
			Renderer::Get()->Init(desc);
		}
		~ScopedRenderer() { Renderer::Get()->Release(); }
	};
}

TEST_CASE("Renderer runs commands, then passes, on the render thread", "[gpu][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	for (bool singleThreaded : { false, true })
	{
		DYNAMIC_SECTION((singleThreaded ? "single threaded" : "render thread"))
		{
			ScopedRenderer scoped(singleThreaded);
			Renderer* pRenderer = Renderer::Get();
			const std::thread::id gameThread = std::this_thread::get_id();

			std::mutex mutex;
			std::vector<std::string> order;
			std::vector<std::thread::id> threads;
			auto record = [&](const std::string& what)
			{
				std::lock_guard<std::mutex> lock(mutex);
				order.push_back(what);
				threads.push_back(std::this_thread::get_id());
			};

			// Added in an order that differs from the order they must run in.
			pRenderer->AddPass("A", [&](RHI::CommandContext&) { record("pass A"); });
			pRenderer->Enqueue([&]() { record("command"); });
			pRenderer->AddPass("B", [&](RHI::CommandContext&) { record("pass B"); });
			pRenderer->SubmitFrame();
			pRenderer->Flush();

			REQUIRE(order == std::vector<std::string>{ "command", "pass A", "pass B" });
			for (std::thread::id id : threads)
				CHECK((id == gameThread) == singleThreaded);
			CHECK(pRenderer->GetSubmittedFrameCount() == 1);
			CHECK(pRenderer->GetRenderedFrameCount() == 1);
		}
	}
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Renderer passes record GPU work", "[gpu][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	ScopedRenderer scoped(false);

	RHI::Ref<RHI::Texture> pTarget = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Renderer Test Target", 64, 64,
		Format::RGBA8_UNORM, RHI::ClearValue::Color(0.f, 0.f, 0.f, 1.f)));
	REQUIRE(pTarget);

	// Several frames that use the same target. The game thread drops its reference while frames may still be pending.
	for (uint32 frame = 0; frame < 8; ++frame)
	{
		Renderer::Get()->AddPass("Clear", [pTarget](RHI::CommandContext& context)
			{
				context.ClearColor(*pTarget);
				context.Transition(*pTarget, RHI::ResourceState::PixelShaderResource);
			});
		Renderer::Get()->SubmitFrame();
	}
	pTarget.reset(); // The passes keep it alive.
	Renderer::Get()->Flush();
	CHECK(Renderer::Get()->GetRenderedFrameCount() == 8);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("The game thread is at most one frame ahead of the render thread", "[gpu][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	ScopedRenderer scoped(false);
	Renderer* pRenderer = Renderer::Get();

	std::atomic<uint64> renderedInPasses = 0;
	for (uint64 frame = 1; frame <= 6; ++frame)
	{
		pRenderer->AddPass("Slow", [&renderedInPasses](RHI::CommandContext&)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
				renderedInPasses++;
			});
		pRenderer->SubmitFrame();
		// SubmitFrame(N) returns once frame N - 1 is done, so the render thread works on N while the game builds N + 1.
		CHECK(pRenderer->GetRenderedFrameCount() + 1 >= frame);
		CHECK(renderedInPasses + 1 >= frame);
	}
	pRenderer->Flush();
	CHECK(renderedInPasses == 6);
}

TEST_CASE("Renderer::Release renders the frames already submitted", "[gpu][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	std::atomic<uint32> passes = 0;
	{
		ScopedRenderer scoped(false);
		for (int i = 0; i < 3; ++i)
		{
			Renderer::Get()->AddPass("Count", [&passes](RHI::CommandContext&) { passes++; });
			Renderer::Get()->SubmitFrame();
		}
		// Not submitted: dropped by Release.
		Renderer::Get()->AddPass("Never", [&passes](RHI::CommandContext&) { passes += 100; });
	}
	CHECK(passes == 3);
	CHECK_FALSE(Renderer::Get()->IsInitialized());
}
