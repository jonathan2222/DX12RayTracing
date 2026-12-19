#pragma once

/*
	Frame data of the profiler. A FrameRecord is self contained: it owns its CPU scopes, GPU scopes and counter
	samples, so the ring, the capture writer and loaded files can all share the same type.

	The overlay reads frames only through IProfilerDataSource. The live ring, a frozen snapshot and a loaded .rsprof
	file all implement it.
*/

#include "Profiler/ProfilerTypes.h"

#include <deque>
#include <memory>
#include <cmath>

namespace RS::Profiler
{
	class StatsDB;

	// ------------------------------------------------------- Meta -------------------------------------------------------
	struct TimerInfo
	{
		std::string name;
		std::string group;
		uint32 color = 0;			// 0xRRGGBB, never 0 after registration.
		TimerType type = TimerType::CPU;
		uint16 groupIndex = 0;		// Index into Meta::groups.
	};

	// CPU and GPU timers never share a group: "Render" with CPU timers and "Render" with GPU timers are two groups.
	struct GroupInfo
	{
		std::string name;
		TimerType type = TimerType::CPU;
		std::vector<TimerId> timers;
	};

	struct ThreadInfo
	{
		std::string name;
	};

	struct CounterInfo
	{
		std::string name;
		CounterUnit unit = CounterUnit::Count;
		bool resetEveryFrame = false;
	};

	// Names and tables that frames refer to by index.
	struct Meta
	{
		uint64 ticksPerSecond = 1;	// CPU clock (QueryPerformanceFrequency).
		std::vector<TimerInfo> timers;
		std::vector<GroupInfo> groups;
		std::vector<ThreadInfo> threads;
		std::vector<CounterInfo> counters;
		TimerId frameCpuTimer = InvalidTimerId;	// Built-in "Frame/CPU".
		TimerId frameGpuTimer = InvalidTimerId;	// Built-in "Frame/GPU".

		// Fills 'groups' (and TimerInfo::groupIndex) from the timers.
		void RebuildGroups();
		TimerId FindTimer(const std::string& group, const std::string& name) const;
		double TicksToMs(double ticks) const { return ticks * 1000.0 / (double)ticksPerSecond; }
	};

	// ------------------------------------------------------- Frames -------------------------------------------------------
	// One completed scope instance. CPU scopes are stored in the frame in which they end, so a scope can start before
	// FrameRecord::cpuBegin. GPU times are converted to CPU ticks.
	struct ScopeRecord
	{
		uint64 start = 0;
		uint64 end = 0;
		uint32 exclusive = 0;	// Ticks not spent in child scopes (saturated).
		TimerId timer = InvalidTimerId;
		uint16 depth = 0;		// 0 = outermost.
	};

	struct ThreadFrameData
	{
		ThreadId thread = 0;
		uint32 droppedEvents = 0;
		std::vector<ScopeRecord> scopes;	// Ordered by end time.
	};

	struct GpuFrameData
	{
		bool valid = false;				// The GPU results arrived.
		uint64 begin = 0;				// "GPU frame begin/end" timestamps on the graphics queue, in CPU ticks.
		uint64 end = 0;
		uint32 overflow = 0;			// Scopes that did not get timestamps because the query heap was full.
		std::vector<ScopeRecord> queues[GpuQueueCount];	// Ordered by start time.
	};

	// Per timer totals of one frame. All times are ticks.
	struct TimerFrameSample
	{
		TimerId timer = InvalidTimerId;
		uint32 calls = 0;
		double total = 0.0;
		double exclusive = 0.0;
		double callMin = 0.0;
		double callMax = 0.0;
	};

	struct FrameRecord
	{
		uint64 frameIndex = 0;
		uint64 cpuBegin = 0;
		uint64 cpuEnd = 0;
		std::vector<ThreadFrameData> threads;
		GpuFrameData gpu;
		bool gpuPending = false;				// GPU results are still on their way.
		std::vector<double> counters;			// Indexed by CounterId. NaN = no value.
		std::vector<TimerFrameSample> samples;	// Sorted by timer. CPU timers at EndFrame, GPU timers when they arrive.

		size_t GetMemorySize() const;
		double GetCpuTicks() const { return (double)(cpuEnd - cpuBegin); }
		double GetGpuTicks() const { return gpu.valid ? (double)(gpu.end - gpu.begin) : 0.0; }
		const TimerFrameSample* FindSample(TimerId timer) const;
		double GetCounter(CounterId counter) const { return counter < counters.size() ? counters[counter] : std::nan(""); }
	};
	using FrameRef = std::shared_ptr<FrameRecord>;

	// Builds the per timer samples of the frame's CPU scopes (cpu) and/or GPU scopes (gpu), including the built-in
	// Frame/CPU and Frame/GPU timers, and merges them into frame.samples.
	void BuildFrameSamples(FrameRecord& frame, const Meta& meta, bool cpu, bool gpu);

	// --------------------------------------------------- Frame ring ---------------------------------------------------
	// Completed frames, oldest first. Limited by a frame count and a memory budget.
	class FrameRing
	{
	public:
		void Configure(uint32 maxFrames, uint64 memoryBudget);
		void Push(FrameRef pFrame);
		void Clear();

		size_t Size() const { return m_Frames.size(); }
		const FrameRef& At(size_t index) const { return m_Frames[index]; }
		FrameRecord* Find(uint64 frameIndex);
		// Call after a frame in the ring changed size (GPU results arrived).
		void OnFrameResized(size_t oldBytes, size_t newBytes);
		uint64 GetMemoryUsage() const { return m_Bytes; }
		uint32 GetMaxFrames() const { return m_MaxFrames; }

	private:
		void Evict();

		std::deque<FrameRef> m_Frames;
		uint64 m_Bytes = 0;
		uint32 m_MaxFrames = 1024;
		uint64 m_Budget = 64ull << 20;
	};

	// ---------------------------------------------------- Data source ----------------------------------------------------
	class IProfilerDataSource
	{
	public:
		virtual ~IProfilerDataSource() = default;

		virtual const Meta& GetMeta() const = 0;
		virtual size_t GetFrameCount() const = 0;
		virtual const FrameRecord& GetFrame(size_t index) const = 0;	// 0 = oldest.
		virtual const StatsDB& GetStats() const = 0;
		virtual bool IsLive() const = 0;
		virtual const std::string& GetName() const = 0;

		// Index of the last frame with cpuBegin <= ticks (0 if none).
		size_t FindFrameAt(uint64 ticks) const;
		// Index of the frame with this frame index, or SIZE_MAX.
		size_t FindFrameIndex(uint64 frameIndex) const;
	};

	// A fixed list of frames with its own meta and stats: a frozen view, or a loaded file.
	class SnapshotDataSource : public IProfilerDataSource
	{
	public:
		SnapshotDataSource();
		~SnapshotDataSource() override;

		const Meta& GetMeta() const override { return meta; }
		size_t GetFrameCount() const override { return frames.size(); }
		const FrameRecord& GetFrame(size_t index) const override { return *frames[index]; }
		const StatsDB& GetStats() const override { return *pStats; }
		bool IsLive() const override { return false; }
		const std::string& GetName() const override { return name; }

		// Recomputes the stats from the frames (window = all frames).
		void RebuildStats(float emaAlpha);

		Meta meta;
		std::vector<FrameRef> frames;
		std::unique_ptr<StatsDB> pStats;
		std::string name;
	};
}
