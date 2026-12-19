#pragma once

/*
	Timer registry: name, group, color and type (CPU/GPU) of every timer.
	Timers are never removed. The macros cache the TimerId in a static, so the table lives for the whole process
	(it survives Profiler::Release and a new Init).
*/

#include "Profiler/ProfilerFrames.h"

namespace RS::Profiler::Timers
{
	// Thread safe. Returns the existing id for the same group, name and type.
	TimerId Register(const char* pGroup, const char* pName, uint32 color, TimerType type);
	uint32 GetCount();
	// Increases each time a timer is registered or changed.
	uint64 GetVersion();
	// Copies the timer table into meta.timers and rebuilds meta.groups.
	void FillMeta(Meta& meta);
	void SetColor(TimerId timer, uint32 color);
}
