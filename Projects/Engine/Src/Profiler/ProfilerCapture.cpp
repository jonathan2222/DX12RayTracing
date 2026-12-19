#include "PreCompiled.h"
#include "Profiler/ProfilerCapture.h"

#if RS_PROFILER_ENABLED

#include "Profiler/Profiler.h"
#include "Profiler/ProfilerStats.h"

#include <cstdio>
#include <cstring>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <unordered_map>

namespace RS::Profiler::Capture
{
	namespace
	{
		constexpr uint32 MakeTag(const char (&s)[5]) { return (uint32)s[0] | ((uint32)s[1] << 8) | ((uint32)s[2] << 16) | ((uint32)s[3] << 24); }
		constexpr uint32 MagicTag = MakeTag("RSPF");
		constexpr uint32 MetaTag = MakeTag("META");
		constexpr uint32 FrameTag = MakeTag("FRAM");
		constexpr uint32 FooterTag = MakeTag("FOOT");
		constexpr uint32 HeaderSize = 32;

		// ------------------------------------------------- Encoding -------------------------------------------------
		struct ByteWriter
		{
			std::vector<uint8> data;

			void U8(uint8 v) { data.push_back(v); }
			void U32(uint32 v) { Raw(&v, sizeof(v)); }
			void U64(uint64 v) { Raw(&v, sizeof(v)); }
			void F64(double v) { Raw(&v, sizeof(v)); }
			void Raw(const void* p, size_t n) { const uint8* b = (const uint8*)p; data.insert(data.end(), b, b + n); }
			void VarU(uint64 v)
			{
				while (v >= 0x80)
				{
					data.push_back((uint8)(v | 0x80));
					v >>= 7;
				}
				data.push_back((uint8)v);
			}
			void VarS(int64 v) { VarU(((uint64)v << 1) ^ (uint64)(v >> 63)); }	// Zigzag.
			void String(const std::string& s) { VarU(s.size()); Raw(s.data(), s.size()); }
		};

		struct ByteReader
		{
			const uint8* p = nullptr;
			const uint8* end = nullptr;
			bool ok = true;

			bool Has(size_t n) { if ((size_t)(end - p) < n) ok = false; return ok; }
			uint8 U8() { if (!Has(1)) return 0; return *p++; }
			uint32 U32() { uint32 v = 0; if (Has(4)) { memcpy(&v, p, 4); p += 4; } return v; }
			uint64 U64() { uint64 v = 0; if (Has(8)) { memcpy(&v, p, 8); p += 8; } return v; }
			double F64() { double v = 0; if (Has(8)) { memcpy(&v, p, 8); p += 8; } return v; }
			uint64 VarU()
			{
				uint64 v = 0;
				for (uint32 shift = 0; shift < 64; shift += 7)
				{
					if (!Has(1))
						return 0;
					const uint8 b = *p++;
					v |= (uint64)(b & 0x7F) << shift;
					if ((b & 0x80) == 0)
						return v;
				}
				ok = false;
				return 0;
			}
			int64 VarS() { const uint64 v = VarU(); return (int64)(v >> 1) ^ -(int64)(v & 1); }
			std::string String()
			{
				const uint64 n = VarU();
				if (!Has(n))
					return {};
				std::string s((const char*)p, (size_t)n);
				p += n;
				return s;
			}
		};

		void EncodeMeta(const Meta& meta, ByteWriter& w)
		{
			std::vector<std::string> strings;
			std::unordered_map<std::string, uint32> lookup;
			auto index = [&](const std::string& s) -> uint32
			{
				auto it = lookup.find(s);
				if (it != lookup.end())
					return it->second;
				const uint32 i = (uint32)strings.size();
				strings.push_back(s);
				lookup.emplace(s, i);
				return i;
			};

			ByteWriter tables;
			tables.VarU(meta.timers.size());
			for (const TimerInfo& timer : meta.timers)
			{
				tables.VarU(index(timer.name));
				tables.VarU(index(timer.group));
				tables.U32(timer.color);
				tables.U8((uint8)timer.type);
			}
			tables.VarU(meta.threads.size());
			for (const ThreadInfo& thread : meta.threads)
				tables.VarU(index(thread.name));
			tables.VarU(meta.counters.size());
			for (const CounterInfo& counter : meta.counters)
			{
				tables.VarU(index(counter.name));
				tables.U8((uint8)counter.unit);
				tables.U8(counter.resetEveryFrame ? 1 : 0);
			}
			tables.VarU(meta.frameCpuTimer);
			tables.VarU(meta.frameGpuTimer);

			w.VarU(strings.size());
			for (const std::string& s : strings)
				w.String(s);
			w.Raw(tables.data.data(), tables.data.size());
		}

		bool DecodeMeta(ByteReader& r, Meta& meta)
		{
			std::vector<std::string> strings(r.VarU());
			for (std::string& s : strings)
				s = r.String();
			auto str = [&](uint64 i) { return i < strings.size() ? strings[(size_t)i] : std::string("?"); };

			meta.timers.resize((size_t)r.VarU());
			for (TimerInfo& timer : meta.timers)
			{
				timer.name = str(r.VarU());
				timer.group = str(r.VarU());
				timer.color = r.U32();
				timer.type = (TimerType)std::min<uint8>(r.U8(), 1);
			}
			meta.threads.resize((size_t)r.VarU());
			for (ThreadInfo& thread : meta.threads)
				thread.name = str(r.VarU());
			meta.counters.resize((size_t)r.VarU());
			for (CounterInfo& counter : meta.counters)
			{
				counter.name = str(r.VarU());
				counter.unit = (CounterUnit)r.U8();
				counter.resetEveryFrame = r.U8() != 0;
			}
			meta.frameCpuTimer = (TimerId)r.VarU();
			meta.frameGpuTimer = (TimerId)r.VarU();
			meta.RebuildGroups();
			return r.ok;
		}

		void EncodeScopes(const std::vector<ScopeRecord>& scopes, uint64 base, ByteWriter& w)
		{
			w.VarU(scopes.size());
			uint64 previous = base;
			for (const ScopeRecord& scope : scopes)
			{
				w.VarU(scope.timer);
				w.VarU(scope.depth);
				w.VarS((int64)(scope.start - previous));
				w.VarU(scope.end - scope.start);
				w.VarU(scope.exclusive);
				previous = scope.start;
			}
		}

		void DecodeScopes(ByteReader& r, uint64 base, std::vector<ScopeRecord>& scopes)
		{
			const uint64 count = r.VarU();
			if (!r.ok || count > (uint64)(r.end - r.p))
			{
				r.ok = false;
				return;
			}
			scopes.resize((size_t)count);
			uint64 previous = base;
			for (ScopeRecord& scope : scopes)
			{
				scope.timer = (TimerId)r.VarU();
				scope.depth = (uint16)r.VarU();
				scope.start = previous + (uint64)r.VarS();
				scope.end = scope.start + r.VarU();
				scope.exclusive = (uint32)r.VarU();
				previous = scope.start;
			}
		}

		bool SameValue(double a, double b) { return (std::isnan(a) && std::isnan(b)) || a == b; }

		void EncodeFrame(const FrameRecord& frame, std::vector<double>& previousCounters, ByteWriter& w)
		{
			w.VarU(frame.frameIndex);
			w.VarU(frame.cpuBegin);
			w.VarU(frame.cpuEnd - frame.cpuBegin);

			w.VarU(frame.threads.size());
			for (const ThreadFrameData& thread : frame.threads)
			{
				w.VarU(thread.thread);
				w.VarU(thread.droppedEvents);
				EncodeScopes(thread.scopes, frame.cpuBegin, w);
			}

			w.U8(frame.gpu.valid ? 1 : 0);
			if (frame.gpu.valid)
			{
				w.VarS((int64)(frame.gpu.begin - frame.cpuBegin));
				w.VarU(frame.gpu.end - frame.gpu.begin);
				w.VarU(frame.gpu.overflow);
				w.VarU(GpuQueueCount);
				for (const auto& queue : frame.gpu.queues)
					EncodeScopes(queue, frame.gpu.begin, w);
			}

			// Only the counters that changed.
			std::vector<uint32> changed;
			for (uint32 i = 0; i < frame.counters.size(); ++i)
				if (i >= previousCounters.size() || !SameValue(previousCounters[i], frame.counters[i]))
					changed.push_back(i);
			w.VarU(frame.counters.size());
			w.VarU(changed.size());
			for (uint32 i : changed)
			{
				w.VarU(i);
				w.F64(frame.counters[i]);
			}
			previousCounters = frame.counters;
		}

		bool DecodeFrame(ByteReader& r, std::vector<double>& previousCounters, FrameRecord& frame)
		{
			frame.frameIndex = r.VarU();
			frame.cpuBegin = r.VarU();
			frame.cpuEnd = frame.cpuBegin + r.VarU();

			const uint64 threadCount = r.VarU();
			if (!r.ok || threadCount > 0xFFFF)
				return false;
			frame.threads.resize((size_t)threadCount);
			for (ThreadFrameData& thread : frame.threads)
			{
				thread.thread = (ThreadId)r.VarU();
				thread.droppedEvents = (uint32)r.VarU();
				DecodeScopes(r, frame.cpuBegin, thread.scopes);
			}

			frame.gpu.valid = r.U8() != 0;
			if (frame.gpu.valid)
			{
				frame.gpu.begin = frame.cpuBegin + (uint64)r.VarS();
				frame.gpu.end = frame.gpu.begin + r.VarU();
				frame.gpu.overflow = (uint32)r.VarU();
				const uint64 queueCount = r.VarU();
				for (uint64 q = 0; q < queueCount && r.ok; ++q)
				{
					std::vector<ScopeRecord> scopes;
					DecodeScopes(r, frame.gpu.begin, scopes);
					if (q < GpuQueueCount)
						frame.gpu.queues[q] = std::move(scopes);
				}
			}

			const uint64 counterCount = r.VarU();
			const uint64 changedCount = r.VarU();
			if (!r.ok || counterCount > MaxCounters || changedCount > counterCount)
				return false;
			previousCounters.resize((size_t)counterCount, std::nan(""));
			for (uint64 i = 0; i < changedCount; ++i)
			{
				const uint64 index = r.VarU();
				const double value = r.F64();
				if (index < previousCounters.size())
					previousCounters[(size_t)index] = value;
			}
			frame.counters = previousCounters;
			return r.ok;
		}

		// ------------------------------------------------- File -------------------------------------------------
		struct FileOut
		{
			FILE* pFile = nullptr;
			uint64 bytes = 0;
			std::vector<std::pair<uint64, uint64>> frameOffsets; // (frame index, offset)
			std::vector<double> previousCounters;

			bool Open(const std::string& path, uint64 ticksPerSecond, uint64 startTicks, std::string* pError)
			{
				std::error_code ec;
				const std::filesystem::path parent = std::filesystem::path(path).parent_path();
				if (!parent.empty())
					std::filesystem::create_directories(parent, ec);
				pFile = fopen(path.c_str(), "wb");
				if (!pFile)
				{
					if (pError)
						*pError = std::format("Could not open '{}' for writing.", path);
					return false;
				}
				ByteWriter header;
				header.U32(MagicTag);
				header.U32(FileVersion);
				header.U64(ticksPerSecond);
				header.U64(startTicks);
				header.U64(0);
				Write(header.data);
				return true;
			}

			void Write(const std::vector<uint8>& data)
			{
				if (pFile && !data.empty())
				{
					fwrite(data.data(), 1, data.size(), pFile);
					bytes += data.size();
				}
			}

			void Chunk(uint32 tag, const ByteWriter& payload)
			{
				ByteWriter chunk;
				chunk.U32(tag);
				chunk.U32((uint32)payload.data.size());
				Write(chunk.data);
				Write(payload.data);
			}

			void WriteMeta(const Meta& meta)
			{
				ByteWriter payload;
				EncodeMeta(meta, payload);
				Chunk(MetaTag, payload);
			}

			void WriteFrame(const FrameRecord& frame)
			{
				ByteWriter payload;
				EncodeFrame(frame, previousCounters, payload);
				frameOffsets.emplace_back(frame.frameIndex, bytes);
				Chunk(FrameTag, payload);
			}

			void Close()
			{
				if (!pFile)
					return;
				ByteWriter footer;
				footer.VarU(frameOffsets.size());
				for (const auto& [index, offset] : frameOffsets)
				{
					footer.VarU(index);
					footer.U64(offset);
				}
				Chunk(FooterTag, footer);
				fclose(pFile);
				pFile = nullptr;
			}
		};

		std::string EscapeJson(const std::string& s)
		{
			std::string out;
			out.reserve(s.size() + 2);
			for (char c : s)
			{
				switch (c)
				{
				case '"':	out += "\\\""; break;
				case '\\':	out += "\\\\"; break;
				case '\n':	out += "\\n"; break;
				case '\t':	out += "\\t"; break;
				default:
					if ((uint8)c < 0x20)
						out += std::format("\\u{:04x}", (uint32)(uint8)c);
					else
						out += c;
				}
			}
			return out;
		}
	}

	// --------------------------------------------------- Public ---------------------------------------------------
	std::string GetCaptureDirectory()
	{
		return Engine::GetTempFilePath() + "Profiles/";
	}

	std::string MakeCapturePath(const std::string& suffix)
	{
		char modulePath[MAX_PATH] = {};
		GetModuleFileNameA(nullptr, modulePath, MAX_PATH);
		std::string app = std::filesystem::path(modulePath).stem().string();
		if (app.empty())
			app = "App";

		const std::time_t now = std::time(nullptr);
		std::tm local = {};
		localtime_s(&local, &now);
		char stamp[32] = {};
		std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &local);
		return GetCaptureDirectory() + app + "_" + stamp + suffix + FileExtension;
	}

	bool WriteFile(const std::string& path, const Meta& meta, const std::vector<FrameRef>& frames, std::string* pError)
	{
		FileOut file;
		if (!file.Open(path, meta.ticksPerSecond, frames.empty() ? GetTicks() : frames.front()->cpuBegin, pError))
			return false;
		file.WriteMeta(meta);
		for (const FrameRef& pFrame : frames)
			file.WriteFrame(*pFrame);
		file.Close();
		return true;
	}

	bool ReadFile(const std::string& path, ReadResult& result)
	{
		result = ReadResult{};
		FILE* pFile = fopen(path.c_str(), "rb");
		if (!pFile)
		{
			result.error = std::format("Could not open '{}'.", path);
			return false;
		}
		std::vector<uint8> bytes;
		fseek(pFile, 0, SEEK_END);
		const long size = ftell(pFile);
		fseek(pFile, 0, SEEK_SET);
		if (size > 0)
		{
			bytes.resize((size_t)size);
			bytes.resize(fread(bytes.data(), 1, bytes.size(), pFile));
		}
		fclose(pFile);

		ByteReader header{ bytes.data(), bytes.data() + bytes.size() };
		if (bytes.size() < HeaderSize || header.U32() != MagicTag)
		{
			result.error = std::format("'{}' is not a profiler capture (.rsprof).", path);
			return false;
		}
		const uint32 version = header.U32();
		if (version != FileVersion)
		{
			result.error = std::format("'{}' has version {}, but version {} is supported.", path, version, FileVersion);
			return false;
		}
		result.meta.ticksPerSecond = std::max<uint64>(1, header.U64());
		header.U64(); // Start ticks.
		header.U64(); // Reserved.

		bool hasMeta = false;
		std::vector<double> previousCounters;
		const uint8* p = bytes.data() + HeaderSize;
		const uint8* end = bytes.data() + bytes.size();
		while (p < end)
		{
			if (end - p < 8)
			{
				result.truncated = true;
				break;
			}
			uint32 tag = 0, payloadSize = 0;
			memcpy(&tag, p, 4);
			memcpy(&payloadSize, p + 4, 4);
			p += 8;
			if ((uint64)(end - p) < payloadSize)
			{
				result.truncated = true; // Load up to the last complete chunk.
				break;
			}
			ByteReader r{ p, p + payloadSize };
			p += payloadSize;

			if (tag == MetaTag)
			{
				const uint64 ticksPerSecond = result.meta.ticksPerSecond;
				Meta meta;
				meta.ticksPerSecond = ticksPerSecond;
				if (!DecodeMeta(r, meta))
				{
					result.truncated = true;
					break;
				}
				result.meta = std::move(meta);
				hasMeta = true;
			}
			else if (tag == FrameTag)
			{
				auto pFrame = std::make_shared<FrameRecord>();
				if (!hasMeta || !DecodeFrame(r, previousCounters, *pFrame))
				{
					result.truncated = true;
					break;
				}
				result.frames.push_back(std::move(pFrame));
			}
			else if (tag == FooterTag)
				break;
			// Unknown chunks are skipped, so newer writers can add data.
		}

		if (!hasMeta)
		{
			result.error = std::format("'{}' has no timer table.", path);
			return false;
		}
		for (const FrameRef& pFrame : result.frames)
			BuildFrameSamples(*pFrame, result.meta, true, true);
		return true;
	}

	bool ExportChromeTrace(const std::string& path, const IProfilerDataSource& source, size_t first, size_t count, std::string* pError)
	{
		const Meta& meta = source.GetMeta();
		first = std::min(first, source.GetFrameCount());
		count = std::min(count, source.GetFrameCount() - first);
		if (count == 0)
		{
			if (pError)
				*pError = "No frames to export.";
			return false;
		}

		std::error_code ec;
		const std::filesystem::path parent = std::filesystem::path(path).parent_path();
		if (!parent.empty())
			std::filesystem::create_directories(parent, ec);
		FILE* pFile = fopen(path.c_str(), "wb");
		if (!pFile)
		{
			if (pError)
				*pError = std::format("Could not open '{}' for writing.", path);
			return false;
		}

		const uint64 base = source.GetFrame(first).cpuBegin;
		const double toUs = 1e6 / (double)meta.ticksPerSecond;
		auto us = [&](uint64 ticks) { return ((double)(int64)(ticks - base)) * toUs; };
		bool firstEvent = true;
		std::string line;
		auto emit = [&](const std::string& json)
		{
			line = firstEvent ? "\n" : ",\n";
			line += json;
			fwrite(line.data(), 1, line.size(), pFile);
			firstEvent = false;
		};

		fputs("{\"displayTimeUnit\":\"ms\",\"traceEvents\":[", pFile);
		emit("{\"name\":\"process_name\",\"ph\":\"M\",\"pid\":1,\"args\":{\"name\":\"CPU\"}}");
		emit("{\"name\":\"process_name\",\"ph\":\"M\",\"pid\":2,\"args\":{\"name\":\"GPU\"}}");
		for (size_t t = 0; t < meta.threads.size(); ++t)
			emit(std::format("{{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":1,\"tid\":{},\"args\":{{\"name\":\"{}\"}}}}", t, EscapeJson(meta.threads[t].name)));
		for (uint32 q = 0; q < GpuQueueCount; ++q)
			emit(std::format("{{\"name\":\"thread_name\",\"ph\":\"M\",\"pid\":2,\"tid\":{},\"args\":{{\"name\":\"{}\"}}}}", q, ToString((GpuQueue)q)));

		auto timerName = [&](TimerId id) { return id < meta.timers.size() ? EscapeJson(meta.timers[id].name) : std::string("?"); };
		auto timerGroup = [&](TimerId id) { return id < meta.timers.size() ? EscapeJson(meta.timers[id].group) : std::string("?"); };

		for (size_t i = first; i < first + count; ++i)
		{
			const FrameRecord& frame = source.GetFrame(i);
			emit(std::format("{{\"name\":\"Frame {}\",\"cat\":\"Frame\",\"ph\":\"i\",\"s\":\"g\",\"ts\":{:.3f},\"pid\":1,\"tid\":0}}", frame.frameIndex, us(frame.cpuBegin)));
			for (const ThreadFrameData& thread : frame.threads)
				for (const ScopeRecord& scope : thread.scopes)
					emit(std::format("{{\"name\":\"{}\",\"cat\":\"{}\",\"ph\":\"X\",\"ts\":{:.3f},\"dur\":{:.3f},\"pid\":1,\"tid\":{}}}",
						timerName(scope.timer), timerGroup(scope.timer), us(scope.start), (double)(scope.end - scope.start) * toUs, thread.thread));
			if (frame.gpu.valid)
			{
				for (uint32 q = 0; q < GpuQueueCount; ++q)
					for (const ScopeRecord& scope : frame.gpu.queues[q])
						emit(std::format("{{\"name\":\"{}\",\"cat\":\"{}\",\"ph\":\"X\",\"ts\":{:.3f},\"dur\":{:.3f},\"pid\":2,\"tid\":{}}}",
							timerName(scope.timer), timerGroup(scope.timer), us(scope.start), (double)(scope.end - scope.start) * toUs, q));
			}
			for (size_t c = 0; c < frame.counters.size() && c < meta.counters.size(); ++c)
			{
				if (std::isnan(frame.counters[c]))
					continue;
				emit(std::format("{{\"name\":\"{}\",\"ph\":\"C\",\"ts\":{:.3f},\"pid\":1,\"args\":{{\"value\":{}}}}}",
					EscapeJson(meta.counters[c].name), us(frame.cpuBegin), frame.counters[c]));
			}
		}
		fputs("\n]}\n", pFile);
		fclose(pFile);
		return true;
	}

	// --------------------------------------------------- Writer ---------------------------------------------------
	struct Writer::Impl
	{
		struct Job
		{
			FrameRef pFrame;
			std::unique_ptr<Meta> pMeta;
		};

		std::thread thread;
		mutable std::mutex mutex;
		std::condition_variable cv;
		std::vector<Job> queue;
		bool stopRequested = false;
		bool recording = false;
		std::atomic<bool> hitLimit = false;
		std::string path;
		uint64 maxBytes = 0;
		uint64 metaVersion = ~0ull;
		std::atomic<uint64> bytesWritten = 0;
		std::atomic<uint32> framesWritten = 0;
		FileOut file;

		void Run()
		{
			RS_PROFILE_THREAD("ProfilerWriter");
			std::vector<Job> jobs;
			while (true)
			{
				{
					std::unique_lock<std::mutex> lock(mutex);
					cv.wait(lock, [this]() { return stopRequested || !queue.empty(); });
					jobs.swap(queue); // Double buffered: the game keeps queueing while this thread writes.
					if (jobs.empty() && stopRequested)
						break;
				}

				RS_PROFILE_SCOPE_G("Profiler", "Write Capture", 0);
				for (Job& job : jobs)
				{
					if (job.pMeta)
						file.WriteMeta(*job.pMeta);
					if (job.pFrame && !hitLimit)
					{
						file.WriteFrame(*job.pFrame);
						framesWritten.fetch_add(1);
						if (file.bytes >= maxBytes)
							hitLimit = true;
					}
				}
				fflush(file.pFile);
				bytesWritten.store(file.bytes);
				jobs.clear();
			}
			file.Close();
		}
	};

	Writer::Writer() : m_pImpl(std::make_unique<Impl>()) {}

	Writer::~Writer()
	{
		Stop();
	}

	bool Writer::Start(const std::string& path, const Meta& meta, uint64 maxBytes)
	{
		Stop();
		Impl& impl = *m_pImpl;
		impl.file = FileOut{};
		std::string error;
		if (!impl.file.Open(path, meta.ticksPerSecond, GetTicks(), &error))
		{
			RS_LOG_ERROR("[Profiler] {}", error);
			return false;
		}
		impl.file.WriteMeta(meta);
		impl.path = path;
		impl.maxBytes = std::max<uint64>(maxBytes, 1 << 20);
		impl.metaVersion = ~0ull;
		impl.stopRequested = false;
		impl.hitLimit = false;
		impl.bytesWritten = impl.file.bytes;
		impl.framesWritten = 0;
		impl.recording = true;
		impl.thread = std::thread([this]() { m_pImpl->Run(); });
		return true;
	}

	void Writer::Submit(const FrameRef& pFrame, const Meta& meta, uint64 metaVersion)
	{
		Impl& impl = *m_pImpl;
		if (!impl.recording)
			return;
		{
			std::lock_guard<std::mutex> lock(impl.mutex);
			Impl::Job job;
			if (metaVersion != impl.metaVersion)
			{
				job.pMeta = std::make_unique<Meta>(meta);
				impl.metaVersion = metaVersion;
			}
			job.pFrame = pFrame;
			impl.queue.push_back(std::move(job));
		}
		impl.cv.notify_one();
	}

	void Writer::Stop()
	{
		Impl& impl = *m_pImpl;
		if (!impl.recording)
			return;
		{
			std::lock_guard<std::mutex> lock(impl.mutex);
			impl.stopRequested = true;
		}
		impl.cv.notify_one();
		if (impl.thread.joinable())
			impl.thread.join();
		impl.recording = false;
		RS_LOG_INFO("[Profiler] Saved {} frames ({:.1f} MB) to '{}'.", impl.framesWritten.load(), impl.file.bytes / (1024.0 * 1024.0), impl.path);
	}

	bool Writer::IsRecording() const { return m_pImpl->recording; }
	const std::string& Writer::GetPath() const { return m_pImpl->path; }
	uint64 Writer::GetBytesWritten() const { return m_pImpl->bytesWritten.load(); }
	uint32 Writer::GetFramesWritten() const { return m_pImpl->framesWritten.load(); }
	bool Writer::HitSizeLimit() const { return m_pImpl->hitLimit.load(); }
}

#endif // RS_PROFILER_ENABLED
