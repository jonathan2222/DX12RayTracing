#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace RS
{
	/*
		Worker threads for work that splits into independent pieces (EngineLoop starts it before the renderer).

			JobSystem::Get()->ParallelFor(count, 256, [&](uint32 begin, uint32 end)
				{
					for (uint32 i = begin; i < end; ++i)
						Process(items[i]);
				});

		ParallelFor splits [0, count) into ranges of at least 'minRange' items, runs them on the workers and the calling
		thread, and returns when every range is done. A job may call ParallelFor or Wait itself: a thread that waits
		runs queued jobs meanwhile, so nothing deadlocks on a full pool. Without workers (Init not called, one CPU core,
		or -singleThreadedJobs) everything runs on the calling thread, in order.

		Jobs must not throw. Worker threads show in the profiler as "Worker N", with the scopes the jobs open: put an
		RS_PROFILE_SCOPE in the ParallelFor function to see where each range ran.
	*/
	class JobSystem
	{
	public:
		// Counts the unfinished jobs of one Submit or ParallelFor call.
		class Counter
		{
		public:
			bool IsDone() const { return m_Remaining.load(std::memory_order_acquire) == 0; }
		private:
			friend class JobSystem;
			std::atomic<uint32> m_Remaining{ 0 };
		};

		static JobSystem* Get();

		// 'workerCount' 0: one less than the hardware threads (the calling thread helps), at least one.
		void Init(uint32 workerCount = 0);
		// Waits for the queued jobs, then stops the workers.
		void Release();
		uint32 GetWorkerCount() const { return (uint32)m_Workers.size(); }

		// Queues 'job'. Wait on 'counter' (one counter may count several jobs).
		void Submit(std::function<void()> job, Counter& counter);
		// Returns when every job counted by 'counter' is done, running queued jobs meanwhile.
		void Wait(const Counter& counter);

		void ParallelFor(uint32 count, uint32 minRange, const std::function<void(uint32 begin, uint32 end)>& fn);

	private:
		struct Job
		{
			std::function<void()> fn;
			Counter* pCounter;
		};

		void WorkerMain(uint32 index);
		bool TryRunOne();
		static void Run(Job& job);

	private:
		std::vector<std::thread> m_Workers;
		std::deque<Job> m_Queue;
		std::mutex m_Mutex;
		std::condition_variable m_WakeWorkers;
		bool m_Stopping = false;
	};
}
