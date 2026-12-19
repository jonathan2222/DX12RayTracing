#pragma once

/*
	Counters: named values sampled once per frame. Custom counters come from the RS_PROFILE_COUNTER_* macros.
	The built-in system counters cover process memory, process CPU %, video memory (usage and budget) and the RHI
	object counts and bytes per kind.
*/

#include "Profiler/ProfilerFrames.h"

namespace RS::Profiler::Counters
{
	// Thread safe. Returns the existing id if the name is already registered.
	CounterId Register(const char* pName, CounterUnit unit, bool resetEveryFrame);
	void Set(CounterId counter, double value);
	void Add(CounterId counter, double value);

	// Writes the current value of every counter into 'out' (NaN for counters without a value) and resets the
	// per frame counters. Called by EndFrame.
	void Sample(std::vector<double>& out);

	void FillMeta(Meta& meta);	// meta.counters
	uint64 GetVersion();

	// Registers and updates the built-in counters. The OS queries run at most every 'intervalMs'.
	void InitSystemCounters();
	void UpdateSystemCounters(uint64 profilerMemoryBytes, uint32 intervalMs = 100);
}
