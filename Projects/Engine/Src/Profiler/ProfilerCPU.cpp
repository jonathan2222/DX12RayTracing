#include "PreCompiled.h"
#include "Profiler/ProfilerCPU.h"

#if RS_PROFILER_ENABLED

#include "Profiler/Profiler.h"
#include "Utils/Misc/StringUtils.h"

#include <mutex>
#include <algorithm>

namespace RS::Profiler::Internal
{
	std::atomic<bool> g_Collecting = false;
	std::atomic<uint32> g_Generation = 1;
	thread_local ThreadLog* t_pThreadLog = nullptr;
	thread_local uint32 t_Generation = 0;

	ThreadLog::ThreadLog(uint32 capacityPow2, ThreadId id)
	{
		capacity = capacityPow2;
		mask = capacityPow2 - 1;
		threadId = id;
		pEvents = new uint64[capacityPow2];
	}

	ThreadLog::~ThreadLog()
	{
		delete[] pEvents;
	}
}

namespace RS::Profiler::CPU
{
	using Internal::ThreadLog;

	namespace
	{
		struct ThreadState
		{
			std::shared_ptr<ThreadLog> pLog;	// Null once the thread exited and its events were drained.
			std::string name;
			ResolveState resolve;
		};

		struct CPUData
		{
			std::mutex mutex;
			std::vector<ThreadState> threads;	// Indexed by ThreadId.
			uint32 logCapacity = 1u << 16;
			std::atomic<uint64> version = 0;
			uint32 droppedEvents = 0;
			std::vector<uint64> scratch;
		};

		CPUData& GetData()
		{
			static CPUData s_Data;
			return s_Data;
		}

		// Keeps the log alive while the thread runs and marks it retired when the thread exits.
		struct ThreadLogHolder
		{
			std::shared_ptr<ThreadLog> pLog;
			~ThreadLogHolder()
			{
				if (pLog)
					pLog->retired.store(true, std::memory_order_release);
			}
		};
		thread_local ThreadLogHolder t_Holder;
		thread_local std::string t_ThreadName;

		uint32 RoundUpPow2(uint32 v)
		{
			uint32 p = 1024;
			while (p < v && p < (1u << 30))
				p <<= 1;
			return p;
		}
	}

	void ResolveEvents(const uint64* pEvents, size_t count, ResolveState& state, std::vector<ScopeRecord>& out)
	{
		constexpr size_t MaxDepth = 1024;
		for (size_t i = 0; i < count; ++i)
		{
			const uint64 event = pEvents[i];
			const uint64 ticks = state.lastTicks == 0 ? Event::GetTicks(event) : Event::Unwrap(Event::GetTicks(event), state.lastTicks);
			state.lastTicks = ticks;
			const TimerId timer = Event::GetTimer(event);

			switch (Event::GetType(event))
			{
			case EventType::Enter:
			{
				if (state.stack.size() >= MaxDepth)
				{
					state.mismatchedEvents++;
					break;
				}
				OpenScope scope;
				scope.start = ticks;
				scope.timer = timer;
				state.stack.push_back(scope);
				break;
			}
			case EventType::Leave:
			{
				// Normally the top of the stack. Search deeper to recover from lost events.
				size_t index = state.stack.size();
				while (index > 0 && state.stack[index - 1].timer != timer)
					index--;
				if (index == 0)
				{
					state.mismatchedEvents++;
					break;
				}

				// Close the scope and everything opened inside it that never got its Leave.
				while (state.stack.size() >= index)
				{
					const OpenScope scope = state.stack.back();
					state.stack.pop_back();
					const uint64 duration = ticks >= scope.start ? ticks - scope.start : 0;
					const uint64 exclusive = duration - std::min(duration, scope.childTicks);

					ScopeRecord record;
					record.start = scope.start;
					record.end = std::max(ticks, scope.start);
					record.exclusive = (uint32)std::min<uint64>(exclusive, UINT32_MAX);
					record.timer = scope.timer;
					record.depth = (uint16)state.stack.size();
					out.push_back(record);

					if (!state.stack.empty())
						state.stack.back().childTicks += duration;
				}
				break;
			}
			default:
				break; // Meta events are reserved.
			}
		}
	}

	void Init(uint32 logCapacity)
	{
		CPUData& data = GetData();
		std::lock_guard<std::mutex> lock(data.mutex);
		data.logCapacity = RoundUpPow2(logCapacity);
		data.threads.clear();
		data.droppedEvents = 0;
		data.version.fetch_add(1);
		Internal::g_Generation.fetch_add(1); // Threads create new logs.
	}

	void Release()
	{
		CPUData& data = GetData();
		std::lock_guard<std::mutex> lock(data.mutex);
		data.threads.clear(); // Threads that still run keep their log alive through t_Holder until they record again.
		data.scratch.clear();
		data.scratch.shrink_to_fit();
		Internal::g_Generation.fetch_add(1);
	}

	void CollectFrame(FrameRecord& frame)
	{
		CPUData& data = GetData();
		std::lock_guard<std::mutex> lock(data.mutex);
		for (size_t id = 0; id < data.threads.size(); ++id)
		{
			ThreadState& state = data.threads[id];
			if (!state.pLog)
				continue;

			ThreadLog& log = *state.pLog;
			const bool retired = log.retired.load(std::memory_order_acquire);
			const uint32 w = log.writePos.load(std::memory_order_acquire);
			const uint32 r = log.readPos.load(std::memory_order_relaxed);
			const uint32 count = w - r;

			data.scratch.resize(count);
			for (uint32 i = 0; i < count; ++i)
				data.scratch[i] = log.pEvents[(r + i) & log.mask];
			log.readPos.store(w, std::memory_order_release);

			const uint32 dropped = log.dropped.exchange(0, std::memory_order_relaxed);
			data.droppedEvents += dropped;

			if (count > 0 || dropped > 0)
			{
				ThreadFrameData threadData;
				threadData.thread = (ThreadId)id;
				threadData.droppedEvents = dropped;
				ResolveEvents(data.scratch.data(), count, state.resolve, threadData.scopes);
				if (!threadData.scopes.empty() || dropped > 0)
				{
					threadData.scopes.shrink_to_fit();
					frame.threads.push_back(std::move(threadData));
				}
			}

			if (retired)
				state.pLog.reset(); // Nothing more can arrive.
		}
	}

	void SetThreadName(const char* pName)
	{
		const std::string name = pName ? pName : "";
		t_ThreadName = name;
		if (!name.empty())
			SetThreadDescription(GetCurrentThread(), Utils::ToWString(name).c_str());

		if (!Internal::g_Collecting.load(std::memory_order_relaxed))
			return;

		ThreadLog* pLog = Internal::t_pThreadLog;
		if (pLog == nullptr || Internal::t_Generation != Internal::g_Generation.load(std::memory_order_relaxed))
			pLog = Internal::CreateThreadLog(); // Uses t_ThreadName.
		else
		{
			CPUData& data = GetData();
			std::lock_guard<std::mutex> lock(data.mutex);
			if (pLog->threadId < data.threads.size())
				data.threads[pLog->threadId].name = name;
			data.version.fetch_add(1);
		}
	}

	void FillMeta(Meta& meta)
	{
		CPUData& data = GetData();
		std::lock_guard<std::mutex> lock(data.mutex);
		meta.threads.resize(data.threads.size());
		for (size_t i = 0; i < data.threads.size(); ++i)
			meta.threads[i].name = data.threads[i].name;
	}

	uint64 GetVersion()
	{
		return GetData().version.load();
	}

	uint32 GetDroppedEventCount()
	{
		CPUData& data = GetData();
		std::lock_guard<std::mutex> lock(data.mutex);
		return data.droppedEvents;
	}
}

namespace RS::Profiler::Internal
{
	ThreadLog* CreateThreadLog()
	{
		using namespace RS::Profiler::CPU;
		CPUData& data = GetData();
		std::lock_guard<std::mutex> lock(data.mutex);
		if (data.threads.size() >= 0xFFFF)
			return nullptr;

		const ThreadId id = (ThreadId)data.threads.size();
		auto pLog = std::make_shared<ThreadLog>(data.logCapacity, id);

		ThreadState state;
		state.pLog = pLog;
		state.name = !t_ThreadName.empty() ? t_ThreadName : std::format("Thread {}", GetCurrentThreadId());
		state.resolve.lastTicks = GetTicks();
		data.threads.push_back(std::move(state));
		data.version.fetch_add(1);

		t_Holder.pLog = pLog; // The old log (if any) is released here.
		t_pThreadLog = pLog.get();
		t_Generation = g_Generation.load(std::memory_order_relaxed);
		return t_pThreadLog;
	}
}

namespace RS::Profiler
{
	void SetThreadName(const char* pName)
	{
		CPU::SetThreadName(pName);
	}
}

#endif // RS_PROFILER_ENABLED
