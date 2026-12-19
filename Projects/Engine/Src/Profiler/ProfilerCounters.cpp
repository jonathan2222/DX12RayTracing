#include "PreCompiled.h"
#include "Profiler/ProfilerCounters.h"

#if RS_PROFILER_ENABLED

#include "Profiler/Profiler.h"
#include "Graphics/RHI/RHI.h"

#include <psapi.h>
#include <mutex>
#include <unordered_map>
#include <cmath>

namespace RS::Profiler::Counters
{
	namespace
	{
		struct CounterData
		{
			std::mutex mutex;
			std::vector<CounterInfo> infos;
			std::unordered_map<std::string, CounterId> lookup;
			std::atomic<uint64> version = 0;
			std::atomic<double> values[MaxCounters];
			std::atomic<bool> hasValue[MaxCounters];
			std::atomic<uint32> count = 0;

			CounterData()
			{
				for (uint32 i = 0; i < MaxCounters; ++i)
				{
					values[i].store(0.0);
					hasValue[i].store(false);
				}
			}
		};

		CounterData& GetData()
		{
			static CounterData s_Data;
			return s_Data;
		}

		struct SystemCounters
		{
			bool initialized = false;
			CounterId workingSet = InvalidCounterId;
			CounterId privateBytes = InvalidCounterId;
			CounterId cpuPercent = InvalidCounterId;
			CounterId vramLocalUsage = InvalidCounterId;
			CounterId vramLocalBudget = InvalidCounterId;
			CounterId vramNonLocalUsage = InvalidCounterId;
			CounterId vramNonLocalBudget = InvalidCounterId;
			CounterId rhiBuffers = InvalidCounterId;
			CounterId rhiBufferBytes = InvalidCounterId;
			CounterId rhiTextures = InvalidCounterId;
			CounterId rhiTextureBytes = InvalidCounterId;
			CounterId rhiOther = InvalidCounterId;
			CounterId profilerMemory = InvalidCounterId;

			uint64 lastOSQuery = 0;
			uint64 lastProcessTime = 0;	// 100 ns units (kernel + user).
			uint64 lastWallTime = 0;	// QPC ticks.
			uint32 coreCount = 1;
		};
		SystemCounters s_System;

		uint64 FileTimeToU64(const FILETIME& ft) { return ((uint64)ft.dwHighDateTime << 32) | ft.dwLowDateTime; }
	}

	CounterId Register(const char* pName, CounterUnit unit, bool resetEveryFrame)
	{
		const std::string name = (pName && *pName) ? pName : "Unnamed";
		CounterData& data = GetData();
		std::lock_guard<std::mutex> lock(data.mutex);
		auto it = data.lookup.find(name);
		if (it != data.lookup.end())
			return it->second;
		if (data.infos.size() >= MaxCounters)
		{
			RS_LOG_WARNING("[Profiler] Too many counters ({}). '{}' is ignored.", data.infos.size(), name);
			return InvalidCounterId;
		}
		CounterInfo info;
		info.name = name;
		info.unit = unit;
		info.resetEveryFrame = resetEveryFrame;
		const CounterId id = (CounterId)data.infos.size();
		data.infos.push_back(info);
		data.lookup.emplace(name, id);
		data.count.store((uint32)data.infos.size(), std::memory_order_release);
		data.version.fetch_add(1);
		return id;
	}

	void Set(CounterId counter, double value)
	{
		if (counter >= MaxCounters)
			return;
		CounterData& data = GetData();
		data.values[counter].store(value, std::memory_order_relaxed);
		data.hasValue[counter].store(true, std::memory_order_relaxed);
	}

	void Add(CounterId counter, double value)
	{
		if (counter >= MaxCounters)
			return;
		CounterData& data = GetData();
		double current = data.values[counter].load(std::memory_order_relaxed);
		while (!data.values[counter].compare_exchange_weak(current, current + value, std::memory_order_relaxed))
		{
		}
		data.hasValue[counter].store(true, std::memory_order_relaxed);
	}

	void Sample(std::vector<double>& out)
	{
		CounterData& data = GetData();
		const uint32 count = data.count.load(std::memory_order_acquire);
		out.resize(count);
		std::vector<bool> resetEveryFrame;
		{
			std::lock_guard<std::mutex> lock(data.mutex);
			resetEveryFrame.resize(count);
			for (uint32 i = 0; i < count; ++i)
				resetEveryFrame[i] = data.infos[i].resetEveryFrame;
		}
		for (uint32 i = 0; i < count; ++i)
		{
			if (resetEveryFrame[i])
			{
				// Per frame counters read 0 in frames where nothing was added.
				out[i] = data.values[i].exchange(0.0, std::memory_order_relaxed);
				continue;
			}
			out[i] = data.hasValue[i].load(std::memory_order_relaxed) ? data.values[i].load(std::memory_order_relaxed) : std::nan("");
		}
	}

	void FillMeta(Meta& meta)
	{
		CounterData& data = GetData();
		std::lock_guard<std::mutex> lock(data.mutex);
		meta.counters = data.infos;
	}

	uint64 GetVersion()
	{
		return GetData().version.load();
	}

	void InitSystemCounters()
	{
		if (s_System.initialized)
			return;
		s_System.initialized = true;
		s_System.workingSet = Register("Memory/Working Set", CounterUnit::Bytes, false);
		s_System.privateBytes = Register("Memory/Private Bytes", CounterUnit::Bytes, false);
		s_System.cpuPercent = Register("CPU/Process", CounterUnit::Percent, false);
		s_System.vramLocalUsage = Register("VRAM/Local Usage", CounterUnit::Bytes, false);
		s_System.vramLocalBudget = Register("VRAM/Local Budget", CounterUnit::Bytes, false);
		s_System.vramNonLocalUsage = Register("VRAM/Non-Local Usage", CounterUnit::Bytes, false);
		s_System.vramNonLocalBudget = Register("VRAM/Non-Local Budget", CounterUnit::Bytes, false);
		s_System.rhiBuffers = Register("RHI/Buffers", CounterUnit::Count, false);
		s_System.rhiBufferBytes = Register("RHI/Buffer Memory", CounterUnit::Bytes, false);
		s_System.rhiTextures = Register("RHI/Textures", CounterUnit::Count, false);
		s_System.rhiTextureBytes = Register("RHI/Texture Memory", CounterUnit::Bytes, false);
		s_System.rhiOther = Register("RHI/Other Objects", CounterUnit::Count, false);
		s_System.profilerMemory = Register("Profiler/Frame History", CounterUnit::Bytes, false);

		SYSTEM_INFO info;
		GetSystemInfo(&info);
		s_System.coreCount = std::max<uint32>(1, info.dwNumberOfProcessors);
	}

	void UpdateSystemCounters(uint64 profilerMemoryBytes, uint32 intervalMs)
	{
		if (!s_System.initialized)
			InitSystemCounters();

		// Cheap: every frame.
		const RHI::ResourceTracker::Stats rhi = RHI::ResourceTracker::GetStats();
		Set(s_System.rhiBuffers, rhi.bufferCount);
		Set(s_System.rhiBufferBytes, (double)rhi.bufferBytes);
		Set(s_System.rhiTextures, rhi.textureCount);
		Set(s_System.rhiTextureBytes, (double)rhi.textureBytes);
		Set(s_System.rhiOther, rhi.otherCount);
		Set(s_System.profilerMemory, (double)profilerMemoryBytes);

		const uint64 now = GetTicks();
		if (s_System.lastOSQuery != 0 && (now - s_System.lastOSQuery) * 1000 < (uint64)intervalMs * GetTicksPerSecond())
			return;

		PROCESS_MEMORY_COUNTERS_EX memory = {};
		memory.cb = sizeof(memory);
		if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&memory, sizeof(memory)))
		{
			Set(s_System.workingSet, (double)memory.WorkingSetSize);
			Set(s_System.privateBytes, (double)memory.PrivateUsage);
		}

		FILETIME creation, exit, kernel, user;
		if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user))
		{
			const uint64 processTime = FileTimeToU64(kernel) + FileTimeToU64(user);
			if (s_System.lastWallTime != 0)
			{
				const double wallSeconds = (double)(now - s_System.lastWallTime) / (double)GetTicksPerSecond();
				const double cpuSeconds = (double)(processTime - s_System.lastProcessTime) * 1e-7;
				if (wallSeconds > 0.0)
					Set(s_System.cpuPercent, 100.0 * cpuSeconds / (wallSeconds * s_System.coreCount));
			}
			s_System.lastProcessTime = processTime;
			s_System.lastWallTime = now;
		}

		if (RHI::Device::IsCreated())
		{
			const RHI::MemoryInfo vram = RHI::GetDevice()->GetMemoryInfo();
			if (vram.valid)
			{
				Set(s_System.vramLocalUsage, (double)vram.localUsage);
				Set(s_System.vramLocalBudget, (double)vram.localBudget);
				Set(s_System.vramNonLocalUsage, (double)vram.nonLocalUsage);
				Set(s_System.vramNonLocalBudget, (double)vram.nonLocalBudget);
			}
		}
		s_System.lastOSQuery = now;
	}
}

namespace RS::Profiler
{
	CounterId RegisterCounter(const char* pName, CounterUnit unit, bool resetEveryFrame)
	{
		return Counters::Register(pName, unit, resetEveryFrame);
	}

	void CounterSet(CounterId counter, double value)
	{
		Counters::Set(counter, value);
	}

	void CounterAdd(CounterId counter, double value)
	{
		Counters::Add(counter, value);
	}
}

#endif // RS_PROFILER_ENABLED
