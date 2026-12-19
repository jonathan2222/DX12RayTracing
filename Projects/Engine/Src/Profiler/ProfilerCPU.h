#pragma once

/*
	CPU side of the profiler: the per thread event logs and the conversion of raw events into scopes.

	Every thread that records a scope gets a ThreadLog (see Profiler.h): a lock free ring of 8 byte events. The writer
	only writes and publishes its position with one release store. EndFrame drains all logs on the main thread,
	pairs Enter/Leave events per thread and stores the completed scopes in the FrameRecord.

	If a ring overflows within one frame, events are dropped and counted, the writer never blocks. When a thread
	exits its log is retired and freed after its last events were drained.
*/

#include "Profiler/ProfilerFrames.h"

namespace RS::Profiler::CPU
{
	struct OpenScope
	{
		uint64 start = 0;
		uint64 childTicks = 0;	// Inclusive time of the direct children.
		TimerId timer = InvalidTimerId;
	};

	// Per thread state that lives between frames: scopes that are still open, and the last tick for unwrapping.
	struct ResolveState
	{
		std::vector<OpenScope> stack;
		uint64 lastTicks = 0;
		uint32 mismatchedEvents = 0;	// Leave without a matching Enter (for example after dropped events).
	};

	// Converts raw events into completed scopes (appended to 'out' in end order). Scopes that are still open stay in
	// state.stack, so a scope that spans a frame boundary is stored in the frame in which it ends.
	void ResolveEvents(const uint64* pEvents, size_t count, ResolveState& state, std::vector<ScopeRecord>& out);

	void Init(uint32 logCapacity);
	void Release();

	// Drains every thread log and appends one ThreadFrameData per thread that had scopes to 'frame'.
	void CollectFrame(FrameRecord& frame);

	void SetThreadName(const char* pName);
	void FillMeta(Meta& meta);		// meta.threads
	uint64 GetVersion();
	uint32 GetDroppedEventCount();	// Since Init.
}
