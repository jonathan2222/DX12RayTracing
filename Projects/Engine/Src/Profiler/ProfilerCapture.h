#pragma once

/*
	Capture files (.rsprof), little endian.

	Header (32 bytes)	magic "RSPF", version (u32), CPU ticks per second (u64), start ticks (u64), reserved (u64)
	Chunks				tag (u32), payload size (u32), payload
		"META"			String table, timer table (name, group, color, type), thread table, counter table.
						Written before the first frame and again whenever a table changed. A reader uses the last one.
		"FRAM"			One frame: index, CPU begin/end, per thread scopes, GPU scopes per queue and the counters that
						changed since the previous frame in the file. Ticks are delta encoded as LEB128 varints.
		"FOOT"			Frame index table (frame index, file offset) for fast seeking.
	A truncated file loads up to its last complete chunk.

	The writer runs on a background thread named "ProfilerWriter", which is profiled too.
*/

#include "Profiler/ProfilerFrames.h"

#include <memory>

namespace RS::Profiler::Capture
{
	constexpr uint32 FileVersion = 1;
	constexpr const char* FileExtension = ".rsprof";

	// Writes the frames to a file at once (Save last N frames).
	bool WriteFile(const std::string& path, const Meta& meta, const std::vector<FrameRef>& frames, std::string* pError = nullptr);

	struct ReadResult
	{
		Meta meta;
		std::vector<FrameRef> frames;	// With samples built.
		bool truncated = false;
		std::string error;
	};
	// Returns false on errors that prevent loading anything. A truncated file returns true with result.truncated.
	bool ReadFile(const std::string& path, ReadResult& result);

	// Chrome trace JSON (opens in Perfetto and chrome://tracing). Frames [first, first + count).
	bool ExportChromeTrace(const std::string& path, const IProfilerDataSource& source, size_t first, size_t count, std::string* pError = nullptr);

	// Streams frames to a file on a background thread (Record and Capture next N frames).
	class Writer
	{
	public:
		Writer();
		~Writer();

		bool Start(const std::string& path, const Meta& meta, uint64 maxBytes = 1ull << 30);
		// Queues a completed frame. The meta is written first if its version changed.
		void Submit(const FrameRef& pFrame, const Meta& meta, uint64 metaVersion);
		void Stop();	// Flushes, writes the footer and closes the file.

		bool IsRecording() const;
		const std::string& GetPath() const;
		uint64 GetBytesWritten() const;
		uint32 GetFramesWritten() const;
		bool HitSizeLimit() const;

	private:
		struct Impl;
		std::unique_ptr<Impl> m_pImpl;
	};

	// Temp/Profiles/<app>_<date>_<time>.rsprof
	std::string MakeCapturePath(const std::string& suffix = "");
	std::string GetCaptureDirectory();
}
