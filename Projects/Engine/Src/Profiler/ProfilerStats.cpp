#include "PreCompiled.h"
#include "Profiler/ProfilerStats.h"

#if RS_PROFILER_ENABLED

#include <algorithm>

namespace RS::Profiler
{
	// ---------------------------------------------------- TimerStats ----------------------------------------------------
	void TimerStats::SetWindow(uint32 window)
	{
		m_Window.assign(std::max(1u, window), Entry{});
		Reset();
	}

	void TimerStats::Reset()
	{
		m_Head = 0;
		m_Count = 0;
		m_SumTotal = m_SumExclusive = m_SumCalls = 0.0;
		m_ActiveCount = 0;
		m_Min = m_Max = m_ExclusiveMax = 0.0;
		m_CallsMax = 0;
		m_HasMinMax = false;
		m_Ema = 0.0;
		m_HasEma = false;
		m_MinAll = m_MaxAll = 0.0;
		m_HasAll = false;
		m_CallMin = m_CallMax = 0.0;
		m_Last = Entry{};
		m_Ran = false;
	}

	void TimerStats::SetOnlyActiveFrames(bool onlyActive)
	{
		if (m_OnlyActive == onlyActive)
			return;
		m_OnlyActive = onlyActive;
		RescanWindow();
	}

	void TimerStats::RescanWindow()
	{
		m_HasMinMax = false;
		m_Min = m_Max = m_ExclusiveMax = 0.0;
		m_CallsMax = 0;
		const uint32 size = (uint32)m_Window.size();
		for (uint32 i = 0; i < m_Count; ++i)
		{
			const Entry& e = m_Window[(m_Head + size - m_Count + i) % size];
			if (!Counts(e))
				continue;
			if (!m_HasMinMax)
			{
				m_Min = m_Max = e.total;
				m_ExclusiveMax = e.exclusive;
				m_CallsMax = e.calls;
				m_HasMinMax = true;
				continue;
			}
			m_Min = std::min(m_Min, e.total);
			m_Max = std::max(m_Max, e.total);
			m_ExclusiveMax = std::max(m_ExclusiveMax, e.exclusive);
			m_CallsMax = std::max(m_CallsMax, e.calls);
		}
	}

	void TimerStats::Push(const TimerFrameSample& sample, float emaAlpha)
	{
		if (m_Window.empty())
			SetWindow(120);

		const uint32 size = (uint32)m_Window.size();
		Entry entry;
		entry.total = sample.total;
		entry.exclusive = sample.exclusive;
		entry.calls = sample.calls;

		// Evict the oldest value when the window is full.
		bool rescan = false;
		if (m_Count == size)
		{
			const Entry& old = m_Window[m_Head];
			m_SumTotal -= old.total;
			m_SumExclusive -= old.exclusive;
			m_SumCalls -= old.calls;
			if (old.calls > 0)
				m_ActiveCount--;
			if (m_HasMinMax && Counts(old))
				rescan = old.total == m_Min || old.total == m_Max || old.exclusive == m_ExclusiveMax || old.calls == m_CallsMax;
			m_Count--;
		}

		m_Window[m_Head] = entry;
		m_Head = (m_Head + 1) % size;
		m_Count++;
		m_SumTotal += entry.total;
		m_SumExclusive += entry.exclusive;
		m_SumCalls += entry.calls;
		if (entry.calls > 0)
			m_ActiveCount++;

		if (rescan)
			RescanWindow();
		else if (Counts(entry))
		{
			if (!m_HasMinMax)
			{
				m_Min = m_Max = entry.total;
				m_ExclusiveMax = entry.exclusive;
				m_CallsMax = entry.calls;
				m_HasMinMax = true;
			}
			else
			{
				m_Min = std::min(m_Min, entry.total);
				m_Max = std::max(m_Max, entry.total);
				m_ExclusiveMax = std::max(m_ExclusiveMax, entry.exclusive);
				m_CallsMax = std::max(m_CallsMax, entry.calls);
			}
		}

		if (Counts(entry))
		{
			if (!m_HasEma)
			{
				m_Ema = entry.total;
				m_HasEma = true;
			}
			else
				m_Ema += (double)emaAlpha * (entry.total - m_Ema);

			if (!m_HasAll)
			{
				m_MinAll = m_MaxAll = entry.total;
				m_HasAll = true;
			}
			else
			{
				m_MinAll = std::min(m_MinAll, entry.total);
				m_MaxAll = std::max(m_MaxAll, entry.total);
			}
		}

		if (sample.calls > 0)
		{
			if (!m_Ran)
			{
				m_CallMin = sample.callMin;
				m_CallMax = sample.callMax;
			}
			else
			{
				m_CallMin = std::min(m_CallMin, sample.callMin);
				m_CallMax = std::max(m_CallMax, sample.callMax);
			}
			m_Ran = true;
		}
		m_Last = entry;
	}

	TimerStatsView TimerStats::GetView() const
	{
		TimerStatsView view;
		view.ran = m_Ran;
		view.windowCount = m_Count;
		view.last = m_Last.total;
		view.lastExclusive = m_Last.exclusive;
		view.lastCalls = m_Last.calls;
		const uint32 denominator = m_OnlyActive ? m_ActiveCount : m_Count;
		if (denominator > 0)
		{
			view.avg = m_SumTotal / denominator;
			view.exclusiveAvg = m_SumExclusive / denominator;
			view.callsAvg = m_SumCalls / denominator;
		}
		view.min = m_Min;
		view.max = m_Max;
		view.exclusiveMax = m_ExclusiveMax;
		view.callsMax = m_CallsMax;
		view.minAll = m_MinAll;
		view.maxAll = m_MaxAll;
		view.ema = m_Ema;
		view.callMin = m_CallMin;
		view.callMax = m_CallMax;
		return view;
	}

	void TimerStats::GetWindowValues(std::vector<float>& out) const
	{
		out.clear();
		const uint32 size = (uint32)m_Window.size();
		out.reserve(m_Count);
		for (uint32 i = 0; i < m_Count; ++i)
			out.push_back((float)m_Window[(m_Head + size - m_Count + i) % size].total);
	}

	// ----------------------------------------------------- StatsDB -----------------------------------------------------
	void StatsDB::Configure(uint32 window, float emaAlpha)
	{
		window = std::max(1u, window);
		m_EmaAlpha = emaAlpha;
		if (window == m_Window)
			return;
		m_Window = window;
		for (TimerStats& stats : m_Timers)
			stats.SetWindow(m_Window);
	}

	TimerStats& StatsDB::GetOrCreate(TimerId timer)
	{
		while (m_Timers.size() <= timer)
		{
			m_Timers.emplace_back();
			m_Timers.back().SetWindow(m_Window);
		}
		return m_Timers[timer];
	}

	void StatsDB::AddFrame(TimerType type, const std::vector<TimerFrameSample>& samples, const Meta& meta)
	{
		m_FrameCount[(uint32)type]++;
		if (!meta.timers.empty())
			GetOrCreate((TimerId)(meta.timers.size() - 1));

		size_t sampleIndex = 0;
		const size_t timerCount = std::max(meta.timers.size(), samples.empty() ? 0 : (size_t)samples.back().timer + 1);
		for (size_t id = 0; id < timerCount; ++id)
		{
			while (sampleIndex < samples.size() && samples[sampleIndex].timer < id)
				sampleIndex++;
			const bool hasSample = sampleIndex < samples.size() && samples[sampleIndex].timer == id;
			const TimerType timerType = id < meta.timers.size() ? meta.timers[id].type : TimerType::CPU;
			if (timerType != type)
				continue;

			if (hasSample)
				GetOrCreate((TimerId)id).Push(samples[sampleIndex], m_EmaAlpha);
			else if (id < m_Timers.size() && m_Timers[id].HasRun())
			{
				TimerFrameSample zero;
				zero.timer = (TimerId)id;
				m_Timers[id].Push(zero, m_EmaAlpha);
			}
		}
	}

	void StatsDB::Reset()
	{
		for (TimerStats& stats : m_Timers)
			stats.Reset();
	}

	void StatsDB::Reset(TimerId timer)
	{
		if (timer < m_Timers.size())
			m_Timers[timer].Reset();
	}

	void StatsDB::SetOnlyActiveFrames(TimerId timer, bool onlyActive)
	{
		GetOrCreate(timer).SetOnlyActiveFrames(onlyActive);
	}

	bool StatsDB::GetOnlyActiveFrames(TimerId timer) const
	{
		return timer < m_Timers.size() && m_Timers[timer].GetOnlyActiveFrames();
	}

	TimerStatsView StatsDB::Get(TimerId timer) const
	{
		if (timer >= m_Timers.size())
			return {};
		return m_Timers[timer].GetView();
	}
}

#endif // RS_PROFILER_ENABLED
