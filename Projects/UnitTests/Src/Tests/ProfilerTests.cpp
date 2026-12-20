#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Profiler/Profiler.h"

#if RS_PROFILER_ENABLED

#include "Profiler/ProfilerCore.h"
#include "Profiler/ProfilerCPU.h"
#include "Profiler/ProfilerCapture.h"

#include <thread>
#include <filesystem>
#include <fstream>
#include <cstdio>

using namespace RS::Profiler;

namespace
{
	// A profiler without GPU, overlay, settings and console commands.
	ProfilerDesc MakeTestDesc()
	{
		ProfilerDesc desc;
		desc.enableGPU = false;
		desc.enableOverlay = false;
		desc.loadSettings = false;
		desc.registerConsoleCommands = false;
		desc.threadLogCapacity = 1u << 18;
		return desc;
	}

	struct ScopedProfiler
	{
		explicit ScopedProfiler(const ProfilerDesc& desc = MakeTestDesc()) { Init(desc); }
		~ScopedProfiler() { Release(); }
	};

	TimerFrameSample Sample(TimerId timer, double total, uint32 calls = 1)
	{
		TimerFrameSample sample;
		sample.timer = timer;
		sample.calls = calls;
		sample.total = total;
		sample.exclusive = total;
		sample.callMin = sample.callMax = calls > 0 ? total / calls : 0.0;
		return sample;
	}

	uint64 CountScopes(const FrameRecord& frame, TimerId timer)
	{
		uint64 count = 0;
		for (const ThreadFrameData& thread : frame.threads)
			for (const ScopeRecord& scope : thread.scopes)
				count += scope.timer == timer ? 1 : 0;
		return count;
	}

	std::string TempFile(const char* pName)
	{
		return (std::filesystem::temp_directory_path() / pName).string();
	}
}

// ===================================================== Events and scopes =====================================================
TEST_CASE("Profiler event packing round trip", "[profiler]")
{
	const uint64 ticks = 0x0000'1234'5678'9ABCull;
	for (EventType type : { EventType::Enter, EventType::Leave, EventType::Meta })
		for (TimerId timer : { (TimerId)0, (TimerId)1, (TimerId)1234, (TimerId)(MaxTimers - 1) })
		{
			const uint64 event = Event::Pack(type, timer, ticks);
			CHECK(Event::GetType(event) == type);
			CHECK(Event::GetTimer(event) == timer);
			CHECK(Event::GetTicks(event) == ticks);
		}

	// Ticks above 48 bits are restored from a nearby reference.
	const uint64 big = (5ull << 48) + 1000;
	CHECK(Event::Unwrap(Event::GetTicks(Event::Pack(EventType::Enter, 1, big)), big - 500) == big);
	// Across a wrap of the low 48 bits.
	const uint64 afterWrap = (6ull << 48) + 10;
	CHECK(Event::Unwrap(Event::GetTicks(Event::Pack(EventType::Enter, 1, afterWrap)), afterWrap - 100) == afterWrap);
}

TEST_CASE("Profiler resolves nested scopes with inclusive and exclusive time", "[profiler]")
{
	const TimerId A = 1, B = 2, C = 3, D = 4;
	const uint64 events[] = {
		Event::Pack(EventType::Enter, A, 100),
		Event::Pack(EventType::Enter, B, 110),
		Event::Pack(EventType::Leave, B, 130),
		Event::Pack(EventType::Enter, C, 140),
		Event::Pack(EventType::Leave, C, 150),
		Event::Pack(EventType::Leave, A, 200),
		Event::Pack(EventType::Enter, D, 210),	// Still open at the end of the "frame".
	};

	CPU::ResolveState state;
	std::vector<ScopeRecord> scopes;
	CPU::ResolveEvents(events, std::size(events), state, scopes);

	REQUIRE(scopes.size() == 3);
	// In end order: B, C, A.
	CHECK(scopes[0].timer == B);
	CHECK(scopes[0].start == 110);
	CHECK(scopes[0].end == 130);
	CHECK(scopes[0].exclusive == 20);
	CHECK(scopes[0].depth == 1);
	CHECK(scopes[1].timer == C);
	CHECK(scopes[1].exclusive == 10);
	CHECK(scopes[1].depth == 1);
	CHECK(scopes[2].timer == A);
	CHECK(scopes[2].end - scopes[2].start == 100);
	CHECK(scopes[2].exclusive == 70);
	CHECK(scopes[2].depth == 0);
	REQUIRE(state.stack.size() == 1);

	// The open scope completes in the next batch.
	const uint64 next[] = { Event::Pack(EventType::Leave, D, 260) };
	scopes.clear();
	CPU::ResolveEvents(next, std::size(next), state, scopes);
	REQUIRE(scopes.size() == 1);
	CHECK(scopes[0].timer == D);
	CHECK(scopes[0].start == 210);
	CHECK(scopes[0].end == 260);
	CHECK(state.stack.empty());
	CHECK(state.mismatchedEvents == 0);

	// A Leave without an Enter is counted, not crashed on.
	scopes.clear();
	CPU::ResolveEvents(next, std::size(next), state, scopes);
	CHECK(scopes.empty());
	CHECK(state.mismatchedEvents == 1);
}

// ========================================================== Stats ==========================================================
TEST_CASE("Profiler stats window average, min and max with eviction", "[profiler]")
{
	TimerStats stats;
	stats.SetWindow(3);
	for (double v : { 5.0, 1.0, 9.0 })
		stats.Push(Sample(0, v), 0.05f);

	TimerStatsView view = stats.GetView();
	CHECK(view.windowCount == 3);
	CHECK(view.avg == Catch::Approx(5.0));
	CHECK(view.min == 1.0);
	CHECK(view.max == 9.0);
	CHECK(view.last == 9.0);

	stats.Push(Sample(0, 2.0), 0.05f);	// Evicts 5: {1, 9, 2}.
	view = stats.GetView();
	CHECK(view.avg == Catch::Approx(4.0));
	CHECK(view.min == 1.0);
	CHECK(view.max == 9.0);

	stats.Push(Sample(0, 3.0), 0.05f);	// Evicts the min 1: {9, 2, 3}.
	view = stats.GetView();
	CHECK(view.min == 2.0);
	CHECK(view.max == 9.0);

	stats.Push(Sample(0, 4.0), 0.05f);	// Evicts the max 9: {2, 3, 4}.
	view = stats.GetView();
	CHECK(view.avg == Catch::Approx(3.0));
	CHECK(view.min == 2.0);
	CHECK(view.max == 4.0);

	// Since reset.
	CHECK(view.minAll == 1.0);
	CHECK(view.maxAll == 9.0);
}

TEST_CASE("Profiler stats EMA", "[profiler]")
{
	TimerStats stats;
	stats.SetWindow(10);
	stats.Push(Sample(0, 10.0), 0.5f);
	CHECK(stats.GetView().ema == Catch::Approx(10.0));
	stats.Push(Sample(0, 20.0), 0.5f);
	CHECK(stats.GetView().ema == Catch::Approx(15.0));
	stats.Push(Sample(0, 20.0), 0.5f);
	CHECK(stats.GetView().ema == Catch::Approx(17.5));
}

TEST_CASE("Profiler stats reset and per call values", "[profiler]")
{
	TimerStats stats;
	stats.SetWindow(10);
	TimerFrameSample sample = Sample(0, 30.0, 3);
	sample.callMin = 5.0;
	sample.callMax = 15.0;
	stats.Push(sample, 0.05f);

	TimerStatsView view = stats.GetView();
	CHECK(view.ran);
	CHECK(view.callsAvg == Catch::Approx(3.0));
	CHECK(view.callsMax == 3);
	CHECK(view.callMin == 5.0);
	CHECK(view.callMax == 15.0);

	stats.Reset();
	view = stats.GetView();
	CHECK_FALSE(view.ran);
	CHECK(view.windowCount == 0);
	CHECK(view.avg == 0.0);
	CHECK(view.max == 0.0);
	CHECK(view.ema == 0.0);
}

TEST_CASE("Profiler stats count frames without calls as zero unless only active frames are averaged", "[profiler]")
{
	Meta meta;
	meta.timers.resize(2);
	meta.timers[0].name = "Always";
	meta.timers[1].name = "Sometimes";
	meta.RebuildGroups();

	StatsDB db;
	db.Configure(4, 0.05f);
	db.AddFrame(TimerType::CPU, { Sample(0, 1.0), Sample(1, 8.0) }, meta);
	db.AddFrame(TimerType::CPU, { Sample(0, 1.0) }, meta);
	db.AddFrame(TimerType::CPU, { Sample(0, 1.0) }, meta);
	db.AddFrame(TimerType::CPU, { Sample(0, 1.0), Sample(1, 4.0) }, meta);

	CHECK(db.Get(1).avg == Catch::Approx(3.0));	// (8 + 0 + 0 + 4) / 4
	CHECK(db.Get(1).min == 0.0);

	db.SetOnlyActiveFrames(1, true);
	CHECK(db.Get(1).avg == Catch::Approx(6.0));	// (8 + 4) / 2
	CHECK(db.Get(1).min == 4.0);
	CHECK(db.Get(0).avg == Catch::Approx(1.0));

	db.Reset(1);
	CHECK_FALSE(db.Get(1).ran);
	CHECK(db.Get(0).ran);
}

// ===================================================== Live profiler =====================================================
TEST_CASE("Profiler records scopes from 8 threads without losing events", "[profiler]")
{
	ScopedProfiler profiler;
	const TimerId timer = RegisterTimer("Test", "Stress");
	constexpr uint32 ThreadCount = 8;
	constexpr uint32 ScopesPerThread = 100000;

	BeginFrame();
	std::vector<std::thread> threads;
	for (uint32 t = 0; t < ThreadCount; ++t)
		threads.emplace_back([timer, t]()
			{
				const std::string name = "Stress " + std::to_string(t);
				SetThreadName(name.c_str());
				for (uint32 i = 0; i < ScopesPerThread; ++i)
				{
					RS_PROFILE_SCOPE_VAR(timer);
				}
			});
	for (std::thread& thread : threads)
		thread.join();
	EndFrame();

	const IProfilerDataSource& source = Core::GetLiveSource();
	REQUIRE(source.GetFrameCount() >= 1);
	const FrameRecord& frame = source.GetFrame(source.GetFrameCount() - 1);
	CHECK(Core::GetDroppedEvents() == 0);
	CHECK(CountScopes(frame, timer) == (uint64)ThreadCount * ScopesPerThread);
	const TimerFrameSample* pSample = frame.FindSample(timer);
	REQUIRE(pSample);
	CHECK(pSample->calls == ThreadCount * ScopesPerThread);
}

TEST_CASE("Profiler frames, nesting and the built-in frame timer", "[profiler]")
{
	ScopedProfiler profiler;
	const TimerId outer = RegisterTimer("Test", "Outer");
	const TimerId inner = RegisterTimer("Test", "Inner");

	for (int f = 0; f < 5; ++f)
	{
		BeginFrame();
		{
			RS_PROFILE_SCOPE_VAR(outer);
			for (int i = 0; i < 3; ++i)
			{
				RS_PROFILE_SCOPE_VAR(inner);
			}
		}
		EndFrame();
	}

	const IProfilerDataSource& source = Core::GetLiveSource();
	REQUIRE(source.GetFrameCount() == 5);
	const Meta& meta = source.GetMeta();
	REQUIRE(meta.frameCpuTimer != InvalidTimerId);
	CHECK(meta.timers[outer].name == "Outer");

	for (size_t i = 1; i < source.GetFrameCount(); ++i)
	{
		CHECK(source.GetFrame(i).frameIndex == source.GetFrame(i - 1).frameIndex + 1);
		CHECK(source.GetFrame(i).cpuBegin == source.GetFrame(i - 1).cpuEnd);	// Frames are contiguous.
	}

	const FrameRecord& frame = source.GetFrame(4);
	const TimerFrameSample* pOuter = frame.FindSample(outer);
	const TimerFrameSample* pInner = frame.FindSample(inner);
	REQUIRE(pOuter);
	REQUIRE(pInner);
	CHECK(pOuter->calls == 1);
	CHECK(pInner->calls == 3);
	CHECK(pOuter->total >= pInner->total);
	CHECK(pOuter->exclusive == Catch::Approx(pOuter->total - pInner->total).margin(1.0));
	REQUIRE(frame.FindSample(meta.frameCpuTimer));
	CHECK(frame.FindSample(meta.frameCpuTimer)->total == Catch::Approx(frame.GetCpuTicks()));

	const TimerStatsView stats = source.GetStats().Get(inner);
	CHECK(stats.windowCount == 5);
	CHECK(stats.callsAvg == Catch::Approx(3.0));

	ResetStats(inner);
	CHECK_FALSE(source.GetStats().Get(inner).ran);
	CHECK(source.GetStats().Get(outer).ran);
	ResetStats();
	CHECK_FALSE(source.GetStats().Get(outer).ran);
}

TEST_CASE("Profiler counters", "[profiler]")
{
	ScopedProfiler profiler;
	const CounterId value = RegisterCounter("Test/Value");
	const CounterId perFrame = RegisterCounter("Test/Per Frame", CounterUnit::Count, true);

	BeginFrame();
	CounterSet(value, 42.0);
	CounterAdd(perFrame, 2.0);
	CounterAdd(perFrame, 3.0);
	EndFrame();
	BeginFrame();
	EndFrame();

	const IProfilerDataSource& source = Core::GetLiveSource();
	REQUIRE(source.GetFrameCount() == 2);
	CHECK(source.GetFrame(0).GetCounter(value) == 42.0);
	CHECK(source.GetFrame(0).GetCounter(perFrame) == 5.0);
	CHECK(source.GetFrame(1).GetCounter(value) == 42.0);	// Kept.
	CHECK(source.GetFrame(1).GetCounter(perFrame) == 0.0);	// Reset every frame.
	CHECK(source.GetMeta().counters[value].name == "Test/Value");
}

TEST_CASE("Profiler scope overhead", "[profiler][benchmark]")
{
	ScopedProfiler profiler;
	const TimerId timer = RegisterTimer("Test", "Overhead");
	constexpr int Frames = 50;
	constexpr int ScopesPerFrame = 20000;

	double seconds = 0.0;
	for (int f = 0; f < Frames; ++f)
	{
		BeginFrame();
		const uint64 start = GetTicks();
		for (int i = 0; i < ScopesPerFrame; ++i)
		{
			RS_PROFILE_SCOPE_VAR(timer);
		}
		seconds += (double)(GetTicks() - start) / (double)GetTicksPerSecond();
		EndFrame();
	}
	const double nsPerScope = seconds * 1e9 / ((double)Frames * ScopesPerFrame);
	std::printf("[Profiler] Scope overhead: %.1f ns per scope (enter + leave).\n", nsPerScope);
	CHECK(Core::GetDroppedEvents() == 0);
	CHECK(nsPerScope < 1000.0);	// Only catches something badly broken, the number is printed above.
}

// ========================================================== Capture ==========================================================
namespace
{
	void MakeCaptureData(Meta& meta, std::vector<FrameRef>& frames, int frameCount)
	{
		meta.ticksPerSecond = 10'000'000;
		meta.timers.resize(4);
		meta.timers[0] = { "CPU", "Frame", 0x5BA55B, TimerType::CPU };
		meta.timers[1] = { "GPU", "Frame", 0xC0703C, TimerType::GPU };
		meta.timers[2] = { "Update", "Game", 0x112233, TimerType::CPU };
		meta.timers[3] = { "Draw", "GPU", 0x445566, TimerType::GPU };
		meta.frameCpuTimer = 0;
		meta.frameGpuTimer = 1;
		meta.threads = { { "Main" }, { "Worker" } };
		meta.counters = { { "Memory/Test", CounterUnit::Bytes, false }, { "Test/Per Frame", CounterUnit::Count, true } };
		meta.RebuildGroups();

		uint64 t = 1'000'000'000ull;
		for (int f = 0; f < frameCount; ++f)
		{
			auto pFrame = std::make_shared<FrameRecord>();
			pFrame->frameIndex = 100 + f;
			pFrame->cpuBegin = t;
			pFrame->cpuEnd = t + 160'000 + f * 7;

			ThreadFrameData main;
			main.thread = 0;
			main.scopes.push_back({ t + 10, t + 5'000, 2'000, 2, 1 });
			main.scopes.push_back({ t + 5, t + 9'000, 5'995, 2, 0 });
			ThreadFrameData worker;
			worker.thread = 1;
			worker.scopes.push_back({ t + 100, t + 400 + f, 300 + (uint32)f, 2, 0 });
			pFrame->threads = { main, worker };

			pFrame->gpu.valid = true;
			pFrame->gpu.begin = t + 20'000;
			pFrame->gpu.end = t + 120'000;
			pFrame->gpu.queues[0].push_back({ t + 30'000, t + 90'000 + f, 60'000 + (uint32)f, 3, 0 });

			pFrame->counters = { 1024.0 * 1024.0 * (f % 3), (double)f };
			BuildFrameSamples(*pFrame, meta, true, true);
			frames.push_back(pFrame);
			t = pFrame->cpuEnd;
		}
	}

	bool SameScopes(const std::vector<ScopeRecord>& a, const std::vector<ScopeRecord>& b)
	{
		if (a.size() != b.size())
			return false;
		for (size_t i = 0; i < a.size(); ++i)
			if (a[i].start != b[i].start || a[i].end != b[i].end || a[i].exclusive != b[i].exclusive || a[i].timer != b[i].timer || a[i].depth != b[i].depth)
				return false;
		return true;
	}
}

TEST_CASE("Profiler capture file round trip", "[profiler]")
{
	Meta meta;
	std::vector<FrameRef> frames;
	MakeCaptureData(meta, frames, 20);

	const std::string path = TempFile("rs_profiler_round_trip.rsprof");
	std::string error;
	REQUIRE(Capture::WriteFile(path, meta, frames, &error));

	Capture::ReadResult result;
	REQUIRE(Capture::ReadFile(path, result));
	CHECK_FALSE(result.truncated);
	REQUIRE(result.frames.size() == frames.size());
	CHECK(result.meta.ticksPerSecond == meta.ticksPerSecond);
	REQUIRE(result.meta.timers.size() == meta.timers.size());
	for (size_t i = 0; i < meta.timers.size(); ++i)
	{
		CHECK(result.meta.timers[i].name == meta.timers[i].name);
		CHECK(result.meta.timers[i].group == meta.timers[i].group);
		CHECK(result.meta.timers[i].color == meta.timers[i].color);
		CHECK(result.meta.timers[i].type == meta.timers[i].type);
	}
	REQUIRE(result.meta.threads.size() == 2);
	CHECK(result.meta.threads[1].name == "Worker");
	REQUIRE(result.meta.counters.size() == 2);
	CHECK(result.meta.counters[0].unit == CounterUnit::Bytes);
	CHECK(result.meta.counters[1].resetEveryFrame);

	for (size_t f = 0; f < frames.size(); ++f)
	{
		const FrameRecord& a = *frames[f];
		const FrameRecord& b = *result.frames[f];
		CHECK(a.frameIndex == b.frameIndex);
		CHECK(a.cpuBegin == b.cpuBegin);
		CHECK(a.cpuEnd == b.cpuEnd);
		REQUIRE(a.threads.size() == b.threads.size());
		for (size_t t = 0; t < a.threads.size(); ++t)
		{
			CHECK(a.threads[t].thread == b.threads[t].thread);
			CHECK(SameScopes(a.threads[t].scopes, b.threads[t].scopes));
		}
		CHECK(b.gpu.valid);
		CHECK(a.gpu.begin == b.gpu.begin);
		CHECK(a.gpu.end == b.gpu.end);
		CHECK(SameScopes(a.gpu.queues[0], b.gpu.queues[0]));
		CHECK(b.GetCounter(0) == a.GetCounter(0));
		CHECK(b.GetCounter(1) == a.GetCounter(1));
		REQUIRE(b.samples.size() == a.samples.size());
		for (size_t s = 0; s < a.samples.size(); ++s)
		{
			CHECK(a.samples[s].timer == b.samples[s].timer);
			CHECK(a.samples[s].calls == b.samples[s].calls);
			CHECK(a.samples[s].total == b.samples[s].total);
		}
	}

	// The Chrome trace export of the loaded data.
	SnapshotDataSource source;
	source.meta = result.meta;
	source.frames = result.frames;
	source.RebuildStats(0.05f);
	const std::string jsonPath = TempFile("rs_profiler_trace.json");
	REQUIRE(Capture::ExportChromeTrace(jsonPath, source, 0, source.GetFrameCount(), &error));
	CHECK(std::filesystem::file_size(jsonPath) > 100);

	std::filesystem::remove(path);
	std::filesystem::remove(jsonPath);
}

TEST_CASE("Profiler capture file that is truncated loads the complete frames", "[profiler]")
{
	Meta meta;
	std::vector<FrameRef> frames;
	MakeCaptureData(meta, frames, 50);

	const std::string path = TempFile("rs_profiler_truncated.rsprof");
	REQUIRE(Capture::WriteFile(path, meta, frames));

	const uintmax_t size = std::filesystem::file_size(path);
	std::filesystem::resize_file(path, size * 6 / 10);

	Capture::ReadResult result;
	REQUIRE(Capture::ReadFile(path, result));
	CHECK(result.truncated);
	CHECK(result.frames.size() > 0);
	CHECK(result.frames.size() < frames.size());
	for (size_t f = 0; f < result.frames.size(); ++f)
		CHECK(result.frames[f]->frameIndex == frames[f]->frameIndex);

	// Not a capture at all.
	{
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		file << "This is not a profiler capture.";
	}
	Capture::ReadResult garbage;
	CHECK_FALSE(Capture::ReadFile(path, garbage));
	CHECK_FALSE(garbage.error.empty());

	std::filesystem::remove(path);
}

TEST_CASE("Profiler recording streams frames to a file", "[profiler]")
{
	ScopedProfiler profiler;
	const TimerId timer = RegisterTimer("Test", "Recorded");

	REQUIRE(StartRecording(10));
	const std::string path = Core::GetRecordingPath();
	for (int f = 0; f < 15 && IsRecording(); ++f)
	{
		BeginFrame();
		{
			RS_PROFILE_SCOPE_VAR(timer);
		}
		EndFrame();
	}
	StopRecording();
	CHECK_FALSE(IsRecording());

	Capture::ReadResult result;
	REQUIRE(Capture::ReadFile(path, result));
	CHECK_FALSE(result.truncated);
	CHECK(result.frames.size() == 10);
	REQUIRE(!result.frames.empty());
	const TimerId loaded = result.meta.FindTimer("Test", "Recorded");
	REQUIRE(loaded != InvalidTimerId);
	REQUIRE(result.frames[0]->FindSample(loaded));
	CHECK(result.frames[0]->FindSample(loaded)->calls == 1);
	std::filesystem::remove(path);
}

// ============================================================ GPU ============================================================
TEST_CASE("Profiler GPU timing", "[profiler][gpu]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	ProfilerDesc desc = MakeTestDesc();
	desc.enableGPU = true;
	ScopedProfiler profiler(desc);
	REQUIRE(Core::IsGpuEnabled());

	auto pBuffer = pDevice->CreateBuffer(RS::RHI::BufferDesc::StructuredBuffer("Profiler Test Buffer", 1 << 20, sizeof(uint32)));
	REQUIRE(pBuffer);
	auto pCopyBuffer = pDevice->CreateBuffer(RS::RHI::BufferDesc::StructuredBuffer("Profiler Test Copy Buffer", 1 << 20, sizeof(uint32)));
	REQUIRE(pCopyBuffer);
	const bool copyTimed = pDevice->GetCapabilities().supportsCopyQueueTimestamps;
	std::vector<uint32> uploadData(1024, 7);

	const IProfilerDataSource& source = Core::GetLiveSource();
	const FrameRecord* pGpuFrame = nullptr;
	for (int f = 0; f < 200 && !pGpuFrame; ++f)
	{
		BeginFrame();
		{
			auto pContext = pDevice->BeginCommandContext("Profiler Test");
			{
				RS_PROFILE_GPU_SCOPE(*pContext, "Test Fill");
				pContext->FillBuffer(*pBuffer, 0, (uint32)f, pBuffer->GetSize());
			}
			pContext->Finish();
		}
		{
			auto pContext = pDevice->BeginCommandContext("Profiler Test Compute", RS::RHI::QueueType::Compute);
			{
				RS_PROFILE_GPU_SCOPE(*pContext, "Test Compute Fill");
				pContext->FillBuffer(*pBuffer, 0, (uint32)f, pBuffer->GetSize());
			}
			pContext->Finish();
		}
		{
			auto pContext = pDevice->BeginCommandContext("Profiler Test Copy", RS::RHI::QueueType::Copy);
			{
				RS_PROFILE_GPU_SCOPE(*pContext, "Test Copy Upload");
				pContext->UpdateBuffer(*pCopyBuffer, 0, uploadData.data(), uploadData.size() * sizeof(uint32));
			}
			pContext->Finish();
		}
		EndFrame();

		for (size_t i = 0; i < source.GetFrameCount(); ++i)
			if (source.GetFrame(i).gpu.valid && !source.GetFrame(i).gpu.queues[(uint32)GpuQueue::Graphics].empty()
				&& !source.GetFrame(i).gpu.queues[(uint32)GpuQueue::Compute].empty()
				&& (!copyTimed || !source.GetFrame(i).gpu.queues[(uint32)GpuQueue::Copy].empty()))
			{
				pGpuFrame = &source.GetFrame(i);
				break;
			}
		if (!pGpuFrame)
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	REQUIRE(pGpuFrame);

	const Meta& meta = source.GetMeta();
	const TimerId fill = meta.FindTimer("GPU", "Test Fill");
	REQUIRE(fill != InvalidTimerId);
	CHECK(meta.timers[fill].type == TimerType::GPU);

	const GpuFrameData& gpu = pGpuFrame->gpu;
	CHECK(gpu.begin <= gpu.end);
	CHECK(gpu.overflow == 0);
	bool found = false;
	for (const ScopeRecord& scope : gpu.queues[(uint32)GpuQueue::Graphics])
	{
		if (scope.timer != fill)
			continue;
		found = true;
		CHECK(scope.start <= scope.end);
		// Calibrated into CPU ticks: within a second of the CPU frame.
		const double distance = std::fabs((double)scope.start - (double)pGpuFrame->cpuBegin);
		CHECK(distance < (double)meta.ticksPerSecond);
	}
	CHECK(found);

	// Every queue has its own track, with scopes from the contexts of that queue only.
	auto queueHas = [&](GpuQueue queue, const char* pName)
		{
			const TimerId timer = meta.FindTimer("GPU", pName);
			for (const ScopeRecord& scope : gpu.queues[(uint32)queue])
				if (scope.timer == timer && scope.start <= scope.end)
					return true;
			return false;
		};
	CHECK(queueHas(GpuQueue::Compute, "Test Compute Fill"));
	CHECK_FALSE(queueHas(GpuQueue::Graphics, "Test Compute Fill"));
	CHECK(queueHas(GpuQueue::Copy, "Test Copy Upload") == copyTimed);
	CHECK_FALSE(queueHas(GpuQueue::Graphics, "Test Copy Upload"));
	CHECK(std::string(ToString(GpuQueue::Copy)) == "Copy");
	REQUIRE(pGpuFrame->FindSample(fill));
	CHECK(pGpuFrame->FindSample(meta.frameGpuTimer));
	CHECK(errors.GetCount() == 0);
}

#endif // RS_PROFILER_ENABLED
