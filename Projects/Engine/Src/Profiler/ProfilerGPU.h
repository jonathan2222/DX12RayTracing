#pragma once

/*
	GPU timing with timestamp queries.

	Per queue (Graphics, Compute) and per frame in flight there is one timestamp query heap and one readback buffer.
	- Query 0 and 1 of the graphics heap are "GPU frame begin/end", written by BeginFrame and EndFrame in their own
	  small contexts. Scope k uses queries 2 + 2k and 3 + 2k.
	- A scope allocates its pair with one atomic add, so contexts can be recorded on any thread.
	- EndFrame resolves the used range into the readback buffer and remembers the fence.
	- Later frames poll the fences. A complete frame is read back, converted to CPU ticks with the clock calibration
	  pair of that frame, and nested by time containment per queue.
	If the heap is full the scope still emits its markers, but it is not timed (counted as overflow).
*/

#include "Profiler/ProfilerFrames.h"

#include <atomic>

namespace RS::RHI { class CommandContext; }

namespace RS::Profiler::GPU
{
	struct CompletedFrame
	{
		uint64 frameIndex = 0;
		GpuFrameData data;
	};

	// Needs the RHI device. Returns false (GPU timing off) without it.
	bool Init(uint32 queryCapacity);
	void Release();
	bool IsEnabled();

	void BeginFrame(uint64 frameIndex);
	void EndFrame();
	// Returns the frames before 'endFrameIndex' whose GPU work finished since the last call. 'wait' blocks until those
	// are done. BeginFrame/EndFrame may run on another thread (the render thread) than this.
	std::vector<CompletedFrame> TakeCompletedFrames(bool wait = false, uint64 endFrameIndex = ~0ull);

	uint32 BeginScope(RHI::CommandContext& context, TimerId timer);
	void EndScope(RHI::CommandContext& context, uint32 token);

	// Nests the scopes of one queue by time containment and fills depth and exclusive time.
	void BuildHierarchy(std::vector<ScopeRecord>& scopes);
}
