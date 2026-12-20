#pragma once

/*
	Internal interface between the profiler core (Profiler.cpp) and the overlay. Not for gameplay code.
*/

#include "Profiler/Profiler.h"
#include "Profiler/ProfilerStats.h"

#if RS_PROFILER_ENABLED

namespace RS::Profiler { class Overlay; }

namespace RS::Profiler::Core
{
	// What the overlay shows: a loaded file, else the frozen snapshot, else the live ring.
	const IProfilerDataSource& GetViewSource();
	const IProfilerDataSource& GetLiveSource();
	// Stats of the view source, for resets from the overlay.
	StatsDB& GetViewStats();

	bool IsViewingFile();
	void CloseFile();

	const ProfilerDesc& GetDesc();
	uint32 GetStatsWindow();
	float GetEmaAlpha();
	void SetEmaAlpha(float alpha);
	uint32 GetHistoryLength();
	void SetHistoryLength(uint32 frames);
	uint64 GetHistoryMemory();

	bool IsGpuEnabled();
	uint32 GetDroppedEvents();
	uint32 GetGpuOverflow();		// Scopes without timestamps in the newest GPU frame.

	// Recording status.
	uint64 GetRecordingBytes();
	uint32 GetRecordingFrames();
	uint32 GetRecordingFramesLeft();	// 0 = until stopped.
	std::string GetRecordingPath();

	// Exports frames [first, first + count) of the view source. Returns the path or "".
	std::string ExportChromeTrace(size_t first, size_t count);

	// True while SaveLastFrames is still writing its file on the ProfilerWriter thread.
	bool IsSaving();
	// Index the next completed frame will get.
	uint64 GetNextFrameIndex();
	Overlay& GetOverlay();

	// A short status message for the overlay (saved files, errors). Empty when there is none.
	const std::string& GetStatusMessage();
	void SetStatusMessage(const std::string& message);
}

#endif // RS_PROFILER_ENABLED
