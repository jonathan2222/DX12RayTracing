#pragma once

/*
	Per timer statistics. Updated once per completed frame with the frame's per timer samples.

	Stat				Definition
	Last				Frame total of the most recent frame.
	Avg					Mean frame total over the window (default 120 frames).
	Min / Max			Over the window. The window is rescanned only when the evicted value was the min or max.
	Min / Max (all)		Since the last reset.
	EMA					ema += alpha * (x - ema).
	Calls/frame			Average over the window, plus the max.
	Call min/max		Shortest and longest single call since the last reset.
	Excl Avg / Max		The same for exclusive time.

	Frames where a timer does not run count as 0, unless the timer averages only active frames (for intermittent work).
	All times are ticks; the caller converts them with Meta::TicksToMs.
*/

#include "Profiler/ProfilerFrames.h"

namespace RS::Profiler
{
	struct TimerStatsView
	{
		bool ran = false;			// The timer ran at least once since the last reset.
		uint32 windowCount = 0;		// Frames in the window.
		double last = 0.0;
		double lastExclusive = 0.0;
		uint32 lastCalls = 0;
		double avg = 0.0;
		double min = 0.0;
		double max = 0.0;
		double minAll = 0.0;
		double maxAll = 0.0;
		double ema = 0.0;
		double exclusiveAvg = 0.0;
		double exclusiveMax = 0.0;
		double callsAvg = 0.0;
		uint32 callsMax = 0;
		double callMin = 0.0;		// Single call, since reset.
		double callMax = 0.0;
	};

	class TimerStats
	{
	public:
		void SetWindow(uint32 window);
		void Push(const TimerFrameSample& sample, float emaAlpha);	// sample.calls == 0: the timer did not run.
		void Reset();
		void SetOnlyActiveFrames(bool onlyActive);
		bool GetOnlyActiveFrames() const { return m_OnlyActive; }
		bool HasRun() const { return m_Ran; }

		TimerStatsView GetView() const;
		// Frame totals in the window, oldest first.
		void GetWindowValues(std::vector<float>& out) const;

	private:
		struct Entry
		{
			double total = 0.0;
			double exclusive = 0.0;
			uint32 calls = 0;
		};

		bool Counts(const Entry& e) const { return !m_OnlyActive || e.calls > 0; }
		void RescanWindow();

		std::vector<Entry> m_Window;
		uint32 m_Head = 0;		// Next write position.
		uint32 m_Count = 0;
		double m_SumTotal = 0.0;
		double m_SumExclusive = 0.0;
		double m_SumCalls = 0.0;
		uint32 m_ActiveCount = 0;
		double m_Min = 0.0;
		double m_Max = 0.0;
		double m_ExclusiveMax = 0.0;
		uint32 m_CallsMax = 0;
		bool m_HasMinMax = false;

		double m_Ema = 0.0;
		bool m_HasEma = false;
		double m_MinAll = 0.0;
		double m_MaxAll = 0.0;
		bool m_HasAll = false;
		double m_CallMin = 0.0;
		double m_CallMax = 0.0;
		Entry m_Last;
		bool m_Ran = false;
		bool m_OnlyActive = false;
	};

	class StatsDB
	{
	public:
		void Configure(uint32 window, float emaAlpha);
		uint32 GetWindow() const { return m_Window; }
		float GetEmaAlpha() const { return m_EmaAlpha; }
		void SetEmaAlpha(float alpha) { m_EmaAlpha = alpha; }

		// Pushes one frame for every timer of 'type' that has run: the timers in 'samples' (sorted by timer) get their
		// value, the others get 0. Samples of other types are ignored.
		void AddFrame(TimerType type, const std::vector<TimerFrameSample>& samples, const Meta& meta);

		void Reset();
		void Reset(TimerId timer);
		void SetOnlyActiveFrames(TimerId timer, bool onlyActive);
		bool GetOnlyActiveFrames(TimerId timer) const;

		TimerStatsView Get(TimerId timer) const;
		const TimerStats* Find(TimerId timer) const { return timer < m_Timers.size() ? &m_Timers[timer] : nullptr; }
		uint64 GetFrameCount(TimerType type) const { return m_FrameCount[(uint32)type]; }

	private:
		TimerStats& GetOrCreate(TimerId timer);

		std::vector<TimerStats> m_Timers;
		uint32 m_Window = 120;
		float m_EmaAlpha = 0.05f;
		uint64 m_FrameCount[2] = {};
	};
}
