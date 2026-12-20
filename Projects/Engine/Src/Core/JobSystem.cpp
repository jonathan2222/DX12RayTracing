#include "PreCompiled.h"
#include "Core/JobSystem.h"

#include "Profiler/Profiler.h"

#include <format>

namespace RS
{
	JobSystem* JobSystem::Get()
	{
		static JobSystem s_Instance;
		return &s_Instance;
	}

	void JobSystem::Init(uint32 workerCount)
	{
		RS_ASSERT(m_Workers.empty(), "JobSystem::Init: already initialized.");
		if (workerCount == 0)
			workerCount = std::max(std::thread::hardware_concurrency(), 2u) - 1;
		m_Stopping = false;
		m_Workers.reserve(workerCount);
		for (uint32 i = 0; i < workerCount; ++i)
			m_Workers.emplace_back([this, i]() { WorkerMain(i); });
		RS_LOG_INFO("JobSystem: {} worker threads.", workerCount);
	}

	void JobSystem::Release()
	{
		{
			std::lock_guard lock(m_Mutex);
			m_Stopping = true;
		}
		m_WakeWorkers.notify_all();
		for (std::thread& worker : m_Workers)
			worker.join();
		m_Workers.clear();
		// Without workers, jobs left in the queue run here (Submit runs jobs inline from now on).
		while (TryRunOne()) {}
	}

	void JobSystem::Submit(std::function<void()> job, Counter& counter)
	{
		counter.m_Remaining.fetch_add(1, std::memory_order_relaxed);
		if (m_Workers.empty())
		{
			Job inlineJob{ std::move(job), &counter };
			Run(inlineJob);
			return;
		}
		{
			std::lock_guard lock(m_Mutex);
			m_Queue.push_back(Job{ std::move(job), &counter });
		}
		m_WakeWorkers.notify_one();
	}

	void JobSystem::Wait(const Counter& counter)
	{
		while (!counter.IsDone())
		{
			// Help with queued jobs (possibly other callers'); when there are none, the last jobs of 'counter' are
			// running on workers.
			if (!TryRunOne())
				std::this_thread::yield();
		}
	}

	void JobSystem::ParallelFor(uint32 count, uint32 minRange, const std::function<void(uint32 begin, uint32 end)>& fn)
	{
		if (count == 0)
			return;
		minRange = std::max(minRange, 1u);
		// A few ranges per thread, so threads that finish early take more.
		const uint32 threads = GetWorkerCount() + 1;
		const uint32 rangeCount = std::min((count + minRange - 1) / minRange, threads * 4);
		if (rangeCount <= 1)
		{
			fn(0, count);
			return;
		}

		const uint32 rangeSize = (count + rangeCount - 1) / rangeCount;
		Counter counter;
		// The first range runs on this thread after the others are queued.
		for (uint32 begin = rangeSize; begin < count; begin += rangeSize)
		{
			const uint32 end = std::min(begin + rangeSize, count);
			Submit([&fn, begin, end]() { fn(begin, end); }, counter);
		}
		fn(0, std::min(rangeSize, count));
		Wait(counter);
	}

	void JobSystem::WorkerMain(uint32 index)
	{
		RS_PROFILE_THREAD(std::format("Worker {}", index).c_str());
		while (true)
		{
			Job job;
			{
				std::unique_lock lock(m_Mutex);
				m_WakeWorkers.wait(lock, [&]() { return m_Stopping || !m_Queue.empty(); });
				if (m_Queue.empty())
					return; // Stopping.
				job = std::move(m_Queue.front());
				m_Queue.pop_front();
			}
			Run(job);
		}
	}

	bool JobSystem::TryRunOne()
	{
		Job job;
		{
			std::lock_guard lock(m_Mutex);
			if (m_Queue.empty())
				return false;
			job = std::move(m_Queue.front());
			m_Queue.pop_front();
		}
		Run(job);
		return true;
	}

	void JobSystem::Run(Job& job)
	{
		job.fn();
		job.pCounter->m_Remaining.fetch_sub(1, std::memory_order_acq_rel);
	}
}
