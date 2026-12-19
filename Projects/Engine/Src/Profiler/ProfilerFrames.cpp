#include "PreCompiled.h"
#include "Profiler/ProfilerFrames.h"

#if RS_PROFILER_ENABLED

#include "Profiler/ProfilerStats.h"

#include <algorithm>
#include <map>

namespace RS::Profiler
{
	// ------------------------------------------------------- Meta -------------------------------------------------------
	void Meta::RebuildGroups()
	{
		groups.clear();
		std::map<std::pair<std::string, TimerType>, uint16> lookup;
		for (size_t id = 0; id < timers.size(); ++id)
		{
			TimerInfo& timer = timers[id];
			auto key = std::make_pair(timer.group, timer.type);
			auto it = lookup.find(key);
			if (it == lookup.end())
			{
				it = lookup.emplace(key, (uint16)groups.size()).first;
				GroupInfo group;
				group.name = timer.group;
				group.type = timer.type;
				groups.push_back(group);
			}
			timer.groupIndex = it->second;
			groups[it->second].timers.push_back((TimerId)id);
		}
	}

	TimerId Meta::FindTimer(const std::string& group, const std::string& name) const
	{
		for (size_t id = 0; id < timers.size(); ++id)
		{
			if (timers[id].name == name && (group.empty() || timers[id].group == group))
				return (TimerId)id;
		}
		return InvalidTimerId;
	}

	// ------------------------------------------------------ Frames ------------------------------------------------------
	size_t FrameRecord::GetMemorySize() const
	{
		size_t bytes = sizeof(FrameRecord);
		for (const ThreadFrameData& thread : threads)
			bytes += sizeof(ThreadFrameData) + thread.scopes.capacity() * sizeof(ScopeRecord);
		for (const auto& queue : gpu.queues)
			bytes += queue.capacity() * sizeof(ScopeRecord);
		bytes += counters.capacity() * sizeof(double);
		bytes += samples.capacity() * sizeof(TimerFrameSample);
		return bytes;
	}

	const TimerFrameSample* FrameRecord::FindSample(TimerId timer) const
	{
		auto it = std::lower_bound(samples.begin(), samples.end(), timer, [](const TimerFrameSample& s, TimerId t) { return s.timer < t; });
		return it != samples.end() && it->timer == timer ? &*it : nullptr;
	}

	void BuildFrameSamples(FrameRecord& frame, const Meta& meta, bool cpu, bool gpu)
	{
		auto typeOf = [&meta](TimerId timer) { return timer < meta.timers.size() ? meta.timers[timer].type : TimerType::CPU; };

		// Keep the samples of the type that is not rebuilt.
		std::vector<TimerFrameSample> result;
		result.reserve(frame.samples.size() + 16);
		for (const TimerFrameSample& sample : frame.samples)
		{
			const TimerType type = typeOf(sample.timer);
			if ((type == TimerType::CPU && !cpu) || (type == TimerType::GPU && !gpu))
				result.push_back(sample);
		}

		// Main thread only: a scratch table indexed by timer.
		static std::vector<TimerFrameSample> s_Accum;
		static std::vector<TimerId> s_Touched;
		s_Touched.clear();
		auto add = [&](TimerId timer, double duration, double exclusive)
		{
			if (timer == InvalidTimerId)
				return;
			if (s_Accum.size() <= timer)
				s_Accum.resize((size_t)timer + 1);
			TimerFrameSample& sample = s_Accum[timer];
			if (sample.calls == 0)
			{
				sample.timer = timer;
				sample.callMin = duration;
				sample.callMax = duration;
				s_Touched.push_back(timer);
			}
			else
			{
				sample.callMin = std::min(sample.callMin, duration);
				sample.callMax = std::max(sample.callMax, duration);
			}
			sample.calls++;
			sample.total += duration;
			sample.exclusive += exclusive;
		};

		if (cpu)
		{
			for (const ThreadFrameData& thread : frame.threads)
				for (const ScopeRecord& scope : thread.scopes)
					add(scope.timer, (double)(scope.end - scope.start), (double)scope.exclusive);
			const double frameTicks = frame.GetCpuTicks();
			add(meta.frameCpuTimer, frameTicks, frameTicks);
		}
		if (gpu && frame.gpu.valid)
		{
			for (const auto& queue : frame.gpu.queues)
				for (const ScopeRecord& scope : queue)
					add(scope.timer, (double)(scope.end - scope.start), (double)scope.exclusive);
			const double gpuTicks = frame.GetGpuTicks();
			add(meta.frameGpuTimer, gpuTicks, gpuTicks);
		}

		for (TimerId timer : s_Touched)
		{
			result.push_back(s_Accum[timer]);
			s_Accum[timer] = TimerFrameSample{};
		}
		std::sort(result.begin(), result.end(), [](const TimerFrameSample& a, const TimerFrameSample& b) { return a.timer < b.timer; });
		frame.samples = std::move(result);
	}

	// ---------------------------------------------------- Frame ring ----------------------------------------------------
	void FrameRing::Configure(uint32 maxFrames, uint64 memoryBudget)
	{
		m_MaxFrames = std::max(1u, maxFrames);
		m_Budget = memoryBudget;
		Evict();
	}

	void FrameRing::Push(FrameRef pFrame)
	{
		if (!pFrame)
			return;
		m_Bytes += pFrame->GetMemorySize();
		m_Frames.push_back(std::move(pFrame));
		Evict();
	}

	void FrameRing::Clear()
	{
		m_Frames.clear();
		m_Bytes = 0;
	}

	void FrameRing::Evict()
	{
		while (!m_Frames.empty() && (m_Frames.size() > m_MaxFrames || (m_Bytes > m_Budget && m_Frames.size() > 1)))
		{
			const size_t bytes = m_Frames.front()->GetMemorySize();
			m_Bytes = m_Bytes >= bytes ? m_Bytes - bytes : 0;
			m_Frames.pop_front();
		}
	}

	FrameRecord* FrameRing::Find(uint64 frameIndex)
	{
		auto it = std::lower_bound(m_Frames.begin(), m_Frames.end(), frameIndex, [](const FrameRef& f, uint64 index) { return f->frameIndex < index; });
		return it != m_Frames.end() && (*it)->frameIndex == frameIndex ? it->get() : nullptr;
	}

	void FrameRing::OnFrameResized(size_t oldBytes, size_t newBytes)
	{
		m_Bytes = m_Bytes + newBytes >= oldBytes ? m_Bytes + newBytes - oldBytes : 0;
		Evict();
	}

	// ---------------------------------------------------- Data source ----------------------------------------------------
	size_t IProfilerDataSource::FindFrameAt(uint64 ticks) const
	{
		size_t lo = 0, hi = GetFrameCount();
		while (lo < hi)
		{
			const size_t mid = (lo + hi) / 2;
			if (GetFrame(mid).cpuBegin <= ticks)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo == 0 ? 0 : lo - 1;
	}

	size_t IProfilerDataSource::FindFrameIndex(uint64 frameIndex) const
	{
		size_t lo = 0, hi = GetFrameCount();
		while (lo < hi)
		{
			const size_t mid = (lo + hi) / 2;
			if (GetFrame(mid).frameIndex < frameIndex)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo < GetFrameCount() && GetFrame(lo).frameIndex == frameIndex ? lo : SIZE_MAX;
	}

	SnapshotDataSource::SnapshotDataSource() : pStats(std::make_unique<StatsDB>()) {}
	SnapshotDataSource::~SnapshotDataSource() = default;

	void SnapshotDataSource::RebuildStats(float emaAlpha)
	{
		pStats = std::make_unique<StatsDB>();
		pStats->Configure((uint32)std::max<size_t>(1, frames.size()), emaAlpha);
		for (const FrameRef& pFrame : frames)
		{
			pStats->AddFrame(TimerType::CPU, pFrame->samples, meta);
			if (pFrame->gpu.valid)
				pStats->AddFrame(TimerType::GPU, pFrame->samples, meta);
		}
	}
}

#endif // RS_PROFILER_ENABLED
