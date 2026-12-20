#include "PreCompiled.h"
#include "Profiler/ProfilerRemote.h"

#if RS_PROFILER_ENABLED

#include "Profiler/ProfilerCore.h"
#include "Profiler/ProfilerOverlay.h"
#include "Core/Remote/RemoteControl.h"
#include "Utils/Misc/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <unordered_map>

namespace RS::Profiler
{
	namespace
	{
		using json = nlohmann::json;
		using RemoteControl::Reply;

		// Results are read by agents: three decimals of a millisecond is plenty and keeps the output short.
		double Round3(double value)
		{
			return std::isfinite(value) ? std::round(value * 1000.0) / 1000.0 : 0.0;
		}

		void RequireInitialized()
		{
			if (!IsInitialized())
				throw std::runtime_error("The profiler is not initialized.");
		}

		// "live": the frames being recorded now. "view": what the overlay shows (a loaded file, else the frozen
		// snapshot, else the live frames).
		const IProfilerDataSource& GetSource(const json& params)
		{
			RequireInitialized();
			const std::string source = params.value("source", std::string("live"));
			if (source == "live")
				return Core::GetLiveSource();
			if (source == "view")
				return Core::GetViewSource();
			throw std::runtime_error("source must be \"live\" or \"view\".");
		}

		std::string TimerName(const Meta& meta, TimerId id)
		{
			const TimerInfo& timer = meta.timers[id];
			return timer.group + "/" + timer.name;
		}

		bool MatchesFilter(const std::string& text, const std::string& lowerFilter)
		{
			return lowerFilter.empty() || Utils::ToLower(text).find(lowerFilter) != std::string::npos;
		}

		// Nearest rank percentile of sorted values.
		double Percentile(const std::vector<double>& sorted, double p)
		{
			if (sorted.empty())
				return 0.0;
			const size_t rank = (size_t)std::ceil(p * (double)sorted.size());
			return sorted[std::clamp<size_t>(rank, 1, sorted.size()) - 1];
		}

		json Distribution(std::vector<double> values)
		{
			if (values.empty())
				return json{ {"frames", 0} };
			std::sort(values.begin(), values.end());
			double sum = 0.0;
			for (double v : values)
				sum += v;
			return json{
				{"frames", values.size()},
				{"avgMs", Round3(sum / (double)values.size())},
				{"minMs", Round3(values.front())},
				{"p50Ms", Round3(Percentile(values, 0.50))},
				{"p90Ms", Round3(Percentile(values, 0.90))},
				{"p95Ms", Round3(Percentile(values, 0.95))},
				{"p99Ms", Round3(Percentile(values, 0.99))},
				{"maxMs", Round3(values.back())},
			};
		}

		struct FrameRange
		{
			size_t first = 0;	// Position in the source (0 = oldest).
			size_t count = 0;
		};

		// The newest 'frames' frames of the source (0 = all of them).
		FrameRange LastFrames(const IProfilerDataSource& source, uint32 frames)
		{
			const size_t total = source.GetFrameCount();
			const size_t count = frames == 0 ? total : std::min<size_t>(frames, total);
			return { total - count, count };
		}

		const char* ToString(TimerType type) { return type == TimerType::GPU ? "gpu" : "cpu"; }

		// ------------------------------------------------------ Frame summary ------------------------------------------------------
		json SummarizeFrames(const IProfilerDataSource& source, FrameRange range, double hitchMs, bool includeFrames)
		{
			const Meta& meta = source.GetMeta();
			std::vector<double> cpu;
			std::vector<double> gpu;
			cpu.reserve(range.count);
			json frameList = json::array();
			for (size_t i = range.first; i < range.first + range.count; ++i)
			{
				const FrameRecord& frame = source.GetFrame(i);
				const double cpuMs = meta.TicksToMs(frame.GetCpuTicks());
				cpu.push_back(cpuMs);
				if (frame.gpu.valid)
					gpu.push_back(meta.TicksToMs(frame.GetGpuTicks()));
				if (includeFrames)
				{
					json entry = { {"frame", frame.frameIndex}, {"cpuMs", Round3(cpuMs)} };
					if (frame.gpu.valid)
						entry["gpuMs"] = Round3(meta.TicksToMs(frame.GetGpuTicks()));
					frameList.push_back(std::move(entry));
				}
			}

			json result;
			result["source"] = source.GetName();
			result["frames"] = range.count;
			if (range.count == 0)
				return result;
			result["firstFrame"] = source.GetFrame(range.first).frameIndex;
			result["lastFrame"] = source.GetFrame(range.first + range.count - 1).frameIndex;
			result["cpu"] = Distribution(cpu);
			result["gpu"] = Distribution(gpu);
			const double avgCpu = result["cpu"]["avgMs"].get<double>();
			result["avgFps"] = avgCpu > 0.0 ? Round3(1000.0 / avgCpu) : 0.0;

			// Hitches: frames whose CPU frame time is above the threshold (default twice the median).
			std::vector<double> sorted = cpu;
			std::sort(sorted.begin(), sorted.end());
			const double threshold = hitchMs > 0.0 ? hitchMs : 2.0 * Percentile(sorted, 0.5);
			std::vector<size_t> hitches;
			for (size_t i = range.first; i < range.first + range.count; ++i)
				if (meta.TicksToMs(source.GetFrame(i).GetCpuTicks()) > threshold)
					hitches.push_back(i);
			std::sort(hitches.begin(), hitches.end(), [&](size_t a, size_t b) { return source.GetFrame(a).GetCpuTicks() > source.GetFrame(b).GetCpuTicks(); });
			json slowest = json::array();
			for (size_t i = 0; i < std::min<size_t>(hitches.size(), 5); ++i)
			{
				const FrameRecord& frame = source.GetFrame(hitches[i]);
				json entry = { {"frame", frame.frameIndex}, {"cpuMs", Round3(meta.TicksToMs(frame.GetCpuTicks()))} };
				if (frame.gpu.valid)
					entry["gpuMs"] = Round3(meta.TicksToMs(frame.GetGpuTicks()));
				slowest.push_back(std::move(entry));
			}
			result["hitches"] = { {"thresholdMs", Round3(threshold)}, {"count", hitches.size()}, {"slowest", slowest} };
			if (includeFrames)
				result["frameList"] = std::move(frameList);
			return result;
		}

		// ------------------------------------------------------- Timer stats -------------------------------------------------------
		struct TimerQuery
		{
			std::string filter;		// Lower case.
			std::string type = "all";
			std::string sort = "avg";
			uint32 limit = 40;
			bool includeIdle = false;
		};

		TimerQuery ReadTimerQuery(const json& params)
		{
			TimerQuery q;
			q.filter = Utils::ToLower(params.value("filter", std::string()));
			q.type = params.value("type", std::string("all"));
			q.sort = params.value("sort", std::string("avg"));
			q.limit = params.value("limit", 40u);
			q.includeIdle = params.value("includeIdle", false);
			if (q.type != "all" && q.type != "cpu" && q.type != "gpu")
				throw std::runtime_error("type must be \"all\", \"cpu\" or \"gpu\".");
			static const char* s_Sorts[] = { "avg", "max", "p95", "last", "exclusive", "calls", "name" };
			if (std::find(std::begin(s_Sorts), std::end(s_Sorts), q.sort) == std::end(s_Sorts))
				throw std::runtime_error("sort must be one of avg, max, p95, last, exclusive, calls, name.");
			return q;
		}

		// Per timer statistics over a range of frames. Frames in which a timer did not run count as 0. GPU timers only
		// use frames whose GPU results arrived.
		json ComputeTimerStats(const IProfilerDataSource& source, FrameRange range, const TimerQuery& query)
		{
			const Meta& meta = source.GetMeta();
			struct Accumulator
			{
				std::vector<double> totals;	// Only frames where the timer ran; padded with zeros at the end.
				double exclusive = 0.0;
				uint64 calls = 0;
				uint32 callsMax = 0;
				double callMax = 0.0;
				uint64 lastFrame = ~0ull;
				double lastTotal = 0.0;
			};
			std::unordered_map<TimerId, Accumulator> accumulators;
			size_t frameCount[2] = {};
			uint64 newestFrame[2] = { ~0ull, ~0ull };

			for (size_t i = range.first; i < range.first + range.count; ++i)
			{
				const FrameRecord& frame = source.GetFrame(i);
				frameCount[0]++;
				newestFrame[0] = frame.frameIndex;
				if (frame.gpu.valid)
				{
					frameCount[1]++;
					newestFrame[1] = frame.frameIndex;
				}
				for (const TimerFrameSample& sample : frame.samples)
				{
					if (sample.timer >= meta.timers.size() || sample.calls == 0)
						continue;
					if (meta.timers[sample.timer].type == TimerType::GPU && !frame.gpu.valid)
						continue;
					Accumulator& acc = accumulators[sample.timer];
					const double total = meta.TicksToMs(sample.total);
					acc.totals.push_back(total);
					acc.exclusive += meta.TicksToMs(sample.exclusive);
					acc.calls += sample.calls;
					acc.callsMax = std::max(acc.callsMax, sample.calls);
					acc.callMax = std::max(acc.callMax, meta.TicksToMs(sample.callMax));
					acc.lastFrame = frame.frameIndex;
					acc.lastTotal = total;
				}
			}

			const auto frameAvg = [&](TimerId frameTimer, TimerType type) -> double
			{
				auto it = accumulators.find(frameTimer);
				if (frameTimer == InvalidTimerId || it == accumulators.end() || frameCount[(uint32)type] == 0)
					return 0.0;
				double sum = 0.0;
				for (double v : it->second.totals)
					sum += v;
				return sum / (double)frameCount[(uint32)type];
			};
			const double frameAvgMs[2] = { frameAvg(meta.frameCpuTimer, TimerType::CPU), frameAvg(meta.frameGpuTimer, TimerType::GPU) };

			struct Row
			{
				json value;
				double key = 0.0;
				std::string name;
			};
			std::vector<Row> rows;
			for (TimerId id = 0; id < (TimerId)meta.timers.size(); ++id)
			{
				const TimerInfo& timer = meta.timers[id];
				const uint32 type = (uint32)timer.type;
				if (query.type != "all" && query.type != ToString(timer.type))
					continue;
				const std::string name = TimerName(meta, id);
				if (!MatchesFilter(name, query.filter))
					continue;
				auto it = accumulators.find(id);
				if (it == accumulators.end() && !query.includeIdle)
					continue;

				Row row;
				row.name = name;
				const size_t n = frameCount[type];
				if (it == accumulators.end() || n == 0)
				{
					row.value = { {"name", name}, {"type", ToString(timer.type)}, {"activeFrames", 0} };
					rows.push_back(std::move(row));
					continue;
				}
				Accumulator& acc = it->second;
				const size_t active = acc.totals.size();
				double sum = 0.0;
				for (double v : acc.totals)
					sum += v;
				std::vector<double> values = acc.totals;
				values.resize(std::max(n, active), 0.0);
				std::sort(values.begin(), values.end());
				const double avg = sum / (double)n;
				const double last = acc.lastFrame == newestFrame[type] ? acc.lastTotal : 0.0;

				row.value = {
					{"name", name},
					{"type", ToString(timer.type)},
					{"avgMs", Round3(avg)},
					{"minMs", Round3(values.front())},
					{"p50Ms", Round3(Percentile(values, 0.5))},
					{"p95Ms", Round3(Percentile(values, 0.95))},
					{"maxMs", Round3(values.back())},
					{"lastMs", Round3(last)},
					{"exclusiveAvgMs", Round3(acc.exclusive / (double)n)},
					{"callsPerFrame", Round3((double)acc.calls / (double)n)},
					{"callsMax", acc.callsMax},
					{"longestCallMs", Round3(acc.callMax)},
					{"activeFrames", active},
				};
				if (frameAvgMs[type] > 0.0)
					row.value["percentOfFrame"] = Round3(100.0 * avg / frameAvgMs[type]);

				if (query.sort == "avg") row.key = avg;
				else if (query.sort == "max") row.key = values.back();
				else if (query.sort == "p95") row.key = Percentile(values, 0.95);
				else if (query.sort == "last") row.key = last;
				else if (query.sort == "exclusive") row.key = acc.exclusive / (double)n;
				else if (query.sort == "calls") row.key = (double)acc.calls / (double)n;
				rows.push_back(std::move(row));
			}

			if (query.sort == "name")
				std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.name < b.name; });
			else
				std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.key > b.key; });

			json timers = json::array();
			for (size_t i = 0; i < rows.size() && (query.limit == 0 || i < query.limit); ++i)
				timers.push_back(std::move(rows[i].value));

			return json{
				{"source", source.GetName()},
				{"frames", frameCount[0]},
				{"gpuFrames", frameCount[1]},
				{"matchingTimers", rows.size()},
				{"timers", std::move(timers)},
			};
		}

		// ------------------------------------------------------- Frame detail -------------------------------------------------------
		json ScopeList(const Meta& meta, const std::vector<ScopeRecord>& scopes, uint64 origin, double minMs, uint32 maxScopes, size_t& outOmitted)
		{
			std::vector<const ScopeRecord*> kept;
			for (const ScopeRecord& scope : scopes)
				if (scope.timer < meta.timers.size() && meta.TicksToMs((double)(scope.end - scope.start)) >= minMs)
					kept.push_back(&scope);
			outOmitted = scopes.size() - kept.size();
			if (maxScopes > 0 && kept.size() > maxScopes)
			{
				std::partial_sort(kept.begin(), kept.begin() + maxScopes, kept.end(), [](const ScopeRecord* a, const ScopeRecord* b) { return a->end - a->start > b->end - b->start; });
				outOmitted += kept.size() - maxScopes;
				kept.resize(maxScopes);
			}
			std::sort(kept.begin(), kept.end(), [](const ScopeRecord* a, const ScopeRecord* b) { return a->start != b->start ? a->start < b->start : a->depth < b->depth; });

			json list = json::array();
			for (const ScopeRecord* pScope : kept)
			{
				list.push_back({
					{"name", TimerName(meta, pScope->timer)},
					{"depth", pScope->depth},
					{"startMs", Round3(meta.TicksToMs((double)pScope->start - (double)origin))},
					{"ms", Round3(meta.TicksToMs((double)(pScope->end - pScope->start)))},
					{"exclusiveMs", Round3(meta.TicksToMs((double)pScope->exclusive))},
				});
			}
			return list;
		}

		json DescribeFrame(const IProfilerDataSource& source, size_t position, double minMs, uint32 maxScopes)
		{
			const Meta& meta = source.GetMeta();
			const FrameRecord& frame = source.GetFrame(position);
			json result = {
				{"source", source.GetName()},
				{"frame", frame.frameIndex},
				{"cpuMs", Round3(meta.TicksToMs(frame.GetCpuTicks()))},
				{"note", "startMs is relative to the CPU start of the frame. Scopes shorter than minMs are left out."},
			};
			if (frame.gpu.valid)
				result["gpuMs"] = Round3(meta.TicksToMs(frame.GetGpuTicks()));
			else
				result["gpuMs"] = nullptr;

			json threads = json::array();
			for (const ThreadFrameData& thread : frame.threads)
			{
				size_t omitted = 0;
				json scopes = ScopeList(meta, thread.scopes, frame.cpuBegin, minMs, maxScopes, omitted);
				if (scopes.empty() && thread.droppedEvents == 0)
					continue;
				json entry = {
					{"thread", thread.thread < meta.threads.size() ? meta.threads[thread.thread].name : std::format("Thread {}", thread.thread)},
					{"scopes", std::move(scopes)},
					{"omittedScopes", omitted},
				};
				if (thread.droppedEvents > 0)
					entry["droppedEvents"] = thread.droppedEvents;
				threads.push_back(std::move(entry));
			}
			result["threads"] = std::move(threads);

			json queues = json::array();
			if (frame.gpu.valid)
			{
				for (uint32 q = 0; q < GpuQueueCount; ++q)
				{
					if (frame.gpu.queues[q].empty())
						continue;
					size_t omitted = 0;
					queues.push_back({
						{"queue", Profiler::ToString((GpuQueue)q)},
						{"scopes", ScopeList(meta, frame.gpu.queues[q], frame.cpuBegin, minMs, maxScopes, omitted)},
						{"omittedScopes", omitted},
					});
				}
				if (frame.gpu.overflow > 0)
					result["gpuOverflow"] = frame.gpu.overflow;
			}
			result["gpuQueues"] = std::move(queues);
			return result;
		}

		// --------------------------------------------------------- Counters ---------------------------------------------------------
		json ComputeCounters(const IProfilerDataSource& source, FrameRange range, const std::string& lowerFilter)
		{
			const Meta& meta = source.GetMeta();
			json counters = json::array();
			for (CounterId id = 0; id < (CounterId)meta.counters.size(); ++id)
			{
				const CounterInfo& info = meta.counters[id];
				if (!MatchesFilter(info.name, lowerFilter))
					continue;
				double sum = 0.0;
				double minValue = 0.0;
				double maxValue = 0.0;
				double current = std::nan("");
				uint32 samples = 0;
				for (size_t i = range.first; i < range.first + range.count; ++i)
				{
					const double v = source.GetFrame(i).GetCounter(id);
					if (std::isnan(v))
						continue;
					minValue = samples == 0 ? v : std::min(minValue, v);
					maxValue = samples == 0 ? v : std::max(maxValue, v);
					sum += v;
					current = v;
					samples++;
				}
				json entry = { {"name", info.name}, {"unit", Profiler::ToString(info.unit)}, {"perFrame", info.resetEveryFrame} };
				if (samples == 0)
					entry["current"] = nullptr;
				else
				{
					entry["current"] = current;
					entry["min"] = minValue;
					entry["max"] = maxValue;
					entry["avg"] = sum / (double)samples;
				}
				counters.push_back(std::move(entry));
			}
			return json{ {"source", source.GetName()}, {"frames", range.count}, {"counters", std::move(counters)} };
		}

		// ---------------------------------------------------------- Status ----------------------------------------------------------
		const char* ToString(Overlay::Visibility visibility)
		{
			switch (visibility)
			{
			case Overlay::Visibility::Full: return "full";
			case Overlay::Visibility::Hud: return "hud";
			default: return "closed";
			}
		}

		constexpr const char* s_ViewNames[] = { "detailed", "timers", "graphs", "counters" };

		json MakeStatus()
		{
			json status = { {"initialized", IsInitialized()} };
			if (!IsInitialized())
				return status;

			const IProfilerDataSource& live = Core::GetLiveSource();
			const Meta& meta = live.GetMeta();
			Overlay& overlay = Core::GetOverlay();
			const int mode = std::clamp(overlay.GetSettings().mode, 0, (int)Overlay::Mode::Count - 1);

			status["nextFrame"] = Core::GetNextFrameIndex();
			status["historyFrames"] = live.GetFrameCount();
			status["historyLength"] = Core::GetHistoryLength();
			status["historyMemoryBytes"] = Core::GetHistoryMemory();
			status["statsWindow"] = Core::GetStatsWindow();
			status["emaAlpha"] = std::round(Core::GetEmaAlpha() * 1e6) / 1e6;
			status["gpuEnabled"] = Core::IsGpuEnabled();
			status["frozen"] = IsFrozen();
			status["overlay"] = ToString(overlay.GetVisibility());
			status["overlayView"] = s_ViewNames[mode];
			status["viewSource"] = Core::GetViewSource().GetName();
			status["viewingFile"] = Core::IsViewingFile();
			status["recording"] = {
				{"active", IsRecording()},
				{"path", IsRecording() ? Core::GetRecordingPath() : std::string()},
				{"frames", Core::GetRecordingFrames()},
				{"bytes", Core::GetRecordingBytes()},
				{"framesLeft", Core::GetRecordingFramesLeft()},
			};
			status["saving"] = Core::IsSaving();
			status["droppedEvents"] = Core::GetDroppedEvents();
			status["gpuOverflow"] = Core::GetGpuOverflow();
			status["timers"] = meta.timers.size();
			status["counters"] = meta.counters.size();
			json threads = json::array();
			for (const ThreadInfo& thread : meta.threads)
				threads.push_back(thread.name);
			status["threads"] = std::move(threads);

			if (live.GetFrameCount() > 0)
			{
				const FrameRecord& newest = live.GetFrame(live.GetFrameCount() - 1);
				status["lastFrame"] = { {"frame", newest.frameIndex}, {"cpuMs", Round3(meta.TicksToMs(newest.GetCpuTicks()))} };
				for (size_t i = live.GetFrameCount(); i-- > 0;)
				{
					const FrameRecord& frame = live.GetFrame(i);
					if (frame.gpu.valid)
					{
						status["lastGpuFrame"] = { {"frame", frame.frameIndex}, {"gpuMs", Round3(meta.TicksToMs(frame.GetGpuTicks()))} };
						break;
					}
				}
			}
			status["statusMessage"] = Core::GetStatusMessage();
			return status;
		}

		json FileResult(const std::string& path)
		{
			std::error_code ec;
			json result = { {"path", path} };
			const std::filesystem::path absolute = std::filesystem::absolute(path, ec);
			if (!ec)
				result["absolutePath"] = absolute.string();
			const uintmax_t size = std::filesystem::file_size(path, ec);
			result["exists"] = !ec;
			if (!ec)
				result["bytes"] = size;
			return result;
		}
	}

	void RegisterRemoteCommands()
	{
		using RemoteControl::RegisterCommand;

		RegisterCommand({ "profiler.status",
			"Profiler state: frame counter, history size, frozen, overlay visibility and view, recording progress, the "
			"last frame's CPU and GPU time, thread names and the overlay status message.",
			R"({"type":"object","properties":{}})" },
			[](const json&, Reply reply) { reply.Ok(MakeStatus()); });

		RegisterCommand({ "profiler.frames",
			"Frame time summary over the newest N frames of the history: avg/min/p50/p90/p95/p99/max of the CPU frame "
			"time (frame start to frame end on the main thread, so it includes waiting for vsync) and the GPU frame time, "
			"average FPS, and hitches (frames slower than hitchMs, by default twice the median) with the slowest frames. "
			"Start here to see how the application performs.",
			R"({"type":"object","properties":{
				"frames":{"type":"integer","minimum":0,"description":"Newest frames to use. 0 = the whole history. Default 120."},
				"hitchMs":{"type":"number","description":"Hitch threshold in ms. Default: twice the median CPU frame time."},
				"includeFrames":{"type":"boolean","description":"Also list every frame (frame, cpuMs, gpuMs). Default false."},
				"source":{"type":"string","enum":["live","view"],"description":"live (default): the running application. view: what the overlay shows, which is a loaded capture or the frozen snapshot if there is one."}
			}})" },
			[](const json& params, Reply reply)
			{
				const IProfilerDataSource& source = GetSource(params);
				reply.Ok(SummarizeFrames(source, LastFrames(source, params.value("frames", 120u)), params.value("hitchMs", 0.0), params.value("includeFrames", false)));
			});

		RegisterCommand({ "profiler.stats",
			"Per timer statistics over the newest N frames: avg, min, p50, p95, max, last, exclusive avg (time not in "
			"child scopes), calls per frame, longest single call and percent of the frame. Timers are named "
			"\"Group/Name\". Frames in which a timer did not run count as 0.",
			R"({"type":"object","properties":{
				"frames":{"type":"integer","minimum":0,"description":"Newest frames to use. 0 = the whole history. Default 120."},
				"filter":{"type":"string","description":"Case insensitive substring of \"Group/Name\"."},
				"type":{"type":"string","enum":["all","cpu","gpu"],"description":"Default all."},
				"sort":{"type":"string","enum":["avg","max","p95","last","exclusive","calls","name"],"description":"Default avg (largest first)."},
				"limit":{"type":"integer","minimum":0,"description":"Maximum timers returned. 0 = all. Default 40."},
				"includeIdle":{"type":"boolean","description":"Include timers that did not run in the range. Default false."},
				"source":{"type":"string","enum":["live","view"],"description":"live (default) or view (a loaded capture or the frozen snapshot)."}
			}})" },
			[](const json& params, Reply reply)
			{
				const IProfilerDataSource& source = GetSource(params);
				reply.Ok(ComputeTimerStats(source, LastFrames(source, params.value("frames", 120u)), ReadTimerQuery(params)));
			});

		RegisterCommand({ "profiler.measure",
			"Measures the next N frames and answers when they are done (and their GPU results arrived): the frame summary "
			"of profiler.frames plus the timer stats of profiler.stats for exactly those frames. Use it after changing "
			"something to get clean numbers. Takes N frames of wall time.",
			R"({"type":"object","properties":{
				"frames":{"type":"integer","minimum":1,"description":"Frames to measure. At most the history length. Default 120."},
				"hitchMs":{"type":"number","description":"Hitch threshold in ms. Default: twice the median."},
				"filter":{"type":"string","description":"Timer filter, as in profiler.stats."},
				"type":{"type":"string","enum":["all","cpu","gpu"]},
				"sort":{"type":"string","enum":["avg","max","p95","last","exclusive","calls","name"]},
				"limit":{"type":"integer","minimum":0,"description":"Maximum timers returned. Default 40."}
			}})" },
			[](const json& params, Reply reply)
			{
				RequireInitialized();
				const uint32 frames = params.value("frames", 120u);
				if (frames == 0)
					throw std::runtime_error("frames must be at least 1.");
				if (frames > Core::GetHistoryLength())
					throw std::runtime_error(std::format("frames ({}) is larger than the history length ({}). Raise it with profiler.configure historyFrames.", frames, Core::GetHistoryLength()));
				const TimerQuery query = ReadTimerQuery(params);
				const double hitchMs = params.value("hitchMs", 0.0);
				const uint64 firstFrame = Core::GetNextFrameIndex();
				const uint64 lastFrame = firstFrame + frames - 1;

				RemoteControl::AddFrameTask([=]() mutable -> bool
					{
						if (!IsInitialized())
						{
							reply.Error("The profiler was shut down during the measurement.");
							return true;
						}
						const IProfilerDataSource& source = Core::GetLiveSource();
						const size_t lastPos = source.FindFrameIndex(lastFrame);
						if (lastPos == SIZE_MAX)
							return false;
						// GPU results arrive a few frames later. Give up waiting after 64 frames (no GPU timing).
						if (source.GetFrame(lastPos).gpuPending && Core::GetNextFrameIndex() < lastFrame + 64)
							return false;
						const size_t firstPos = source.FindFrameIndex(firstFrame);
						if (firstPos == SIZE_MAX)
						{
							reply.Error("The first measured frame left the history (the memory budget is too small for this many frames).");
							return true;
						}
						const FrameRange range = { firstPos, lastPos - firstPos + 1 };
						json result = SummarizeFrames(source, range, hitchMs, false);
						result["timerStats"] = ComputeTimerStats(source, range, query);
						reply.Ok(result);
						return true;
					});
			});

		RegisterCommand({ "profiler.frame",
			"The scopes of one frame, per thread and GPU queue, in start order: name, depth (0 = outermost), start (ms from "
			"the frame's CPU start), duration and exclusive time. Use it to see what made a slow frame slow.",
			R"({"type":"object","properties":{
				"frame":{"type":"integer","minimum":0,"description":"Frame index (as returned by profiler.frames). Overrides pick."},
				"pick":{"type":"string","enum":["newest","slowest_cpu","slowest_gpu"],"description":"Which frame when frame is not given. newest = the newest frame with GPU results. Default newest."},
				"searchFrames":{"type":"integer","minimum":0,"description":"For slowest_*: newest frames to search. 0 = all. Default 300."},
				"minMs":{"type":"number","description":"Leave out scopes shorter than this. Default 0.02."},
				"maxScopes":{"type":"integer","minimum":0,"description":"Per thread or queue: keep only the longest N scopes. 0 = all. Default 200."},
				"source":{"type":"string","enum":["live","view"],"description":"live (default) or view (a loaded capture or the frozen snapshot)."}
			}})" },
			[](const json& params, Reply reply)
			{
				const IProfilerDataSource& source = GetSource(params);
				if (source.GetFrameCount() == 0)
					throw std::runtime_error("There are no frames yet.");

				size_t position = SIZE_MAX;
				if (params.contains("frame"))
				{
					position = source.FindFrameIndex(params["frame"].get<uint64>());
					if (position == SIZE_MAX)
						throw std::runtime_error(std::format("Frame {} is not in the history (frames {} to {}).", params["frame"].get<uint64>(),
							source.GetFrame(0).frameIndex, source.GetFrame(source.GetFrameCount() - 1).frameIndex));
				}
				else
				{
					const std::string pick = params.value("pick", std::string("newest"));
					if (pick == "newest")
					{
						position = source.GetFrameCount() - 1;
						for (size_t i = source.GetFrameCount(); i-- > 0;)
							if (source.GetFrame(i).gpu.valid)
							{
								position = i;
								break;
							}
					}
					else if (pick == "slowest_cpu" || pick == "slowest_gpu")
					{
						const bool gpu = pick == "slowest_gpu";
						const FrameRange range = LastFrames(source, params.value("searchFrames", 300u));
						double worst = -1.0;
						for (size_t i = range.first; i < range.first + range.count; ++i)
						{
							const FrameRecord& frame = source.GetFrame(i);
							if (gpu && !frame.gpu.valid)
								continue;
							const double ticks = gpu ? frame.GetGpuTicks() : frame.GetCpuTicks();
							if (ticks > worst)
							{
								worst = ticks;
								position = i;
							}
						}
						if (position == SIZE_MAX)
							throw std::runtime_error("No frame with GPU results in the range.");
					}
					else
						throw std::runtime_error("pick must be newest, slowest_cpu or slowest_gpu.");
				}
				reply.Ok(DescribeFrame(source, position, params.value("minMs", 0.02), params.value("maxScopes", 200u)));
			});

		RegisterCommand({ "profiler.counters",
			"Counters over the newest N frames: current, min, max and avg value and the unit (count, bytes, percent, ms). "
			"Covers process memory and CPU %, VRAM usage and budget, RHI object counts and bytes, and custom counters.",
			R"({"type":"object","properties":{
				"filter":{"type":"string","description":"Case insensitive substring of the counter name."},
				"frames":{"type":"integer","minimum":0,"description":"Newest frames to use. 0 = the whole history. Default 120."},
				"source":{"type":"string","enum":["live","view"]}
			}})" },
			[](const json& params, Reply reply)
			{
				const IProfilerDataSource& source = GetSource(params);
				reply.Ok(ComputeCounters(source, LastFrames(source, params.value("frames", 120u)), Utils::ToLower(params.value("filter", std::string()))));
			});

		RegisterCommand({ "profiler.reset",
			"Resets the statistics the overlay shows (all timers, one group, or one timer). Does not change the frame "
			"history, so profiler.stats and profiler.frames are not affected.",
			R"({"type":"object","properties":{
				"target":{"type":"string","description":"A group name, a timer (\"Name\" or \"Group/Name\"), or leave out for all timers."}
			}})" },
			[](const json& params, Reply reply)
			{
				RequireInitialized();
				const std::string target = params.value("target", std::string());
				if (target.empty())
				{
					ResetStats();
					reply.Ok({ {"reset", "all"} });
					return;
				}
				const Meta& meta = Core::GetLiveSource().GetMeta();
				for (const GroupInfo& group : meta.groups)
					if (group.name == target)
					{
						ResetGroup(target.c_str());
						reply.Ok({ {"reset", "group"}, {"name", target} });
						return;
					}
				const size_t slash = target.find('/');
				const TimerId id = slash == std::string::npos ? meta.FindTimer("", target) : meta.FindTimer(target.substr(0, slash), target.substr(slash + 1));
				if (id == InvalidTimerId)
					throw std::runtime_error(std::format("No group or timer named '{}'.", target));
				ResetStats(id);
				reply.Ok({ {"reset", "timer"}, {"name", TimerName(meta, id)} });
			});

		RegisterCommand({ "profiler.configure",
			"Changes profiler settings. Each value is optional. The settings are saved in the engine config on exit.",
			R"({"type":"object","properties":{
				"statsWindow":{"type":"integer","minimum":1,"description":"Frames in the overlay's Avg/Min/Max window."},
				"emaAlpha":{"type":"number","exclusiveMinimum":0,"maximum":1,"description":"Overlay running average factor."},
				"historyFrames":{"type":"integer","minimum":16,"description":"Frames kept in memory (also limited by a 64 MB budget)."}
			}})" },
			[](const json& params, Reply reply)
			{
				RequireInitialized();
				if (params.contains("statsWindow"))
					SetStatsWindow(params["statsWindow"].get<uint32>());
				if (params.contains("emaAlpha"))
					Core::SetEmaAlpha(params["emaAlpha"].get<float>());
				if (params.contains("historyFrames"))
					Core::SetHistoryLength(params["historyFrames"].get<uint32>());
				reply.Ok({ {"statsWindow", Core::GetStatsWindow()}, {"emaAlpha", std::round(Core::GetEmaAlpha() * 1e6) / 1e6}, {"historyFrames", Core::GetHistoryLength()} });
			});

		RegisterCommand({ "profiler.freeze",
			"Freezes or unfreezes the overlay view. Recording continues in the background; source \"view\" then reads the "
			"frozen snapshot.",
			R"({"type":"object","properties":{"frozen":{"type":"boolean"}},"required":["frozen"]})" },
			[](const json& params, Reply reply)
			{
				RequireInitialized();
				SetFrozen(params.at("frozen").get<bool>());
				reply.Ok({ {"frozen", IsFrozen()} });
			});

		RegisterCommand({ "profiler.overlay",
			"Shows or hides the in-game profiler overlay for the person at the screen, and picks its view. \"full\" takes "
			"all keyboard and mouse input from the game until it is closed; \"hud\" is a small corner display that takes "
			"no input. Needs ImGui in the application.",
			R"({"type":"object","properties":{
				"visibility":{"type":"string","enum":["closed","full","hud"]},
				"view":{"type":"string","enum":["detailed","timers","graphs","counters"],"description":"The view of the full overlay."}
			}})" },
			[](const json& params, Reply reply)
			{
				RequireInitialized();
				Overlay& overlay = Core::GetOverlay();
				if (params.contains("view"))
				{
					const std::string view = params["view"].get<std::string>();
					auto it = std::find(std::begin(s_ViewNames), std::end(s_ViewNames), view);
					if (it == std::end(s_ViewNames))
						throw std::runtime_error("view must be detailed, timers, graphs or counters.");
					overlay.GetSettings().mode = (int)(it - std::begin(s_ViewNames));
				}
				if (params.contains("visibility"))
				{
					const std::string visibility = params["visibility"].get<std::string>();
					if (visibility == "closed") overlay.SetVisibility(Overlay::Visibility::Closed);
					else if (visibility == "full") overlay.SetVisibility(Overlay::Visibility::Full);
					else if (visibility == "hud") overlay.SetVisibility(Overlay::Visibility::Hud);
					else throw std::runtime_error("visibility must be closed, full or hud.");
				}
				const int mode = std::clamp(overlay.GetSettings().mode, 0, (int)Overlay::Mode::Count - 1);
				reply.Ok({ {"visibility", ToString(overlay.GetVisibility())}, {"view", s_ViewNames[mode]} });
			});

		RegisterCommand({ "profiler.group_visibility",
			"Shows or hides a timer group in the overlay views. Does not affect what is recorded or returned by the stats commands.",
			R"({"type":"object","properties":{"group":{"type":"string"},"visible":{"type":"boolean"}},"required":["group","visible"]})" },
			[](const json& params, Reply reply)
			{
				RequireInitialized();
				const std::string group = params.at("group").get<std::string>();
				const bool visible = params.at("visible").get<bool>();
				std::vector<std::string>& disabled = Core::GetOverlay().GetSettings().disabledGroups;
				std::erase(disabled, group);
				if (!visible)
					disabled.push_back(group);
				reply.Ok({ {"group", group}, {"visible", visible} });
			});

		RegisterCommand({ "profiler.record_start",
			"Starts recording frames to a new .rsprof file in Temp/Profiles (relative to the application's working "
			"directory). With frames > 0 the recording stops by itself after that many frames; with wait it answers "
			"only then. With frames 0 it records until profiler.record_stop.",
			R"({"type":"object","properties":{
				"frames":{"type":"integer","minimum":0,"description":"Frames to record. 0 = until profiler.record_stop. Default 0."},
				"wait":{"type":"boolean","description":"Answer when the recording is done (needs frames > 0). Default false."}
			}})" },
			[](const json& params, Reply reply)
			{
				RequireInitialized();
				const uint32 frames = params.value("frames", 0u);
				const bool wait = params.value("wait", false);
				if (wait && frames == 0)
					throw std::runtime_error("wait needs frames > 0.");
				if (!StartRecording(frames))
					throw std::runtime_error("Could not start the recording: " + Core::GetStatusMessage());
				const std::string path = Core::GetRecordingPath();
				if (!wait)
				{
					reply.Ok({ {"recording", true}, {"path", path}, {"frames", frames} });
					return;
				}
				RemoteControl::AddFrameTask([=]() mutable -> bool
					{
						if (IsRecording())
							return false;
						json result = FileResult(path);
						result["frames"] = Core::GetRecordingFrames();
						reply.Ok(result);
						return true;
					});
			});

		RegisterCommand({ "profiler.record_stop",
			"Stops the current recording and returns the file.",
			R"({"type":"object","properties":{}})" },
			[](const json&, Reply reply)
			{
				RequireInitialized();
				if (!IsRecording())
					throw std::runtime_error("Not recording.");
				const std::string path = Core::GetRecordingPath();
				StopRecording();
				json result = FileResult(path);
				result["frames"] = Core::GetRecordingFrames();
				reply.Ok(result);
			});

		RegisterCommand({ "profiler.save",
			"Saves the newest N frames of the history (with their GPU results) to a new .rsprof file in Temp/Profiles and "
			"answers when the file is written.",
			R"({"type":"object","properties":{
				"frames":{"type":"integer","minimum":0,"description":"Newest frames to save. 0 = the whole history. Default 0."}
			}})" },
			[](const json& params, Reply reply)
			{
				RequireInitialized();
				const std::string path = SaveLastFrames(params.value("frames", 0u));
				if (path.empty())
					throw std::runtime_error("Nothing was saved: " + Core::GetStatusMessage());
				RemoteControl::AddFrameTask([=]() mutable -> bool
					{
						if (Core::IsSaving())
							return false;
						reply.Ok(FileResult(path));
						return true;
					});
			});

		RegisterCommand({ "profiler.load",
			"Opens a .rsprof capture. The overlay shows it, and the stats commands read it with source \"view\". Relative "
			"paths are relative to the application's working directory.",
			R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})" },
			[](const json& params, Reply reply)
			{
				RequireInitialized();
				if (!LoadCapture(params.at("path").get<std::string>()))
					throw std::runtime_error(Core::GetStatusMessage());
				const IProfilerDataSource& source = Core::GetViewSource();
				json result = { {"source", source.GetName()}, {"frames", source.GetFrameCount()} };
				if (source.GetFrameCount() > 0)
				{
					result["firstFrame"] = source.GetFrame(0).frameIndex;
					result["lastFrame"] = source.GetFrame(source.GetFrameCount() - 1).frameIndex;
				}
				reply.Ok(result);
			});

		RegisterCommand({ "profiler.close_file",
			"Closes the capture opened with profiler.load; the overlay returns to live data.",
			R"({"type":"object","properties":{}})" },
			[](const json&, Reply reply)
			{
				RequireInitialized();
				const bool wasOpen = Core::IsViewingFile();
				Core::CloseFile();
				Core::GetOverlay().OnFileLoaded();
				reply.Ok({ {"closed", wasOpen} });
			});

		RegisterCommand({ "profiler.export_trace",
			"Exports the newest N frames of the overlay's view (a loaded capture, the frozen snapshot, else live) as a "
			"Chrome trace (.json) for https://ui.perfetto.dev or chrome://tracing.",
			R"({"type":"object","properties":{
				"frames":{"type":"integer","minimum":0,"description":"Newest frames to export. 0 = all. Default 300."}
			}})" },
			[](const json& params, Reply reply)
			{
				RequireInitialized();
				const IProfilerDataSource& source = Core::GetViewSource();
				const FrameRange range = LastFrames(source, params.value("frames", 300u));
				if (range.count == 0)
					throw std::runtime_error("There are no frames to export.");
				const std::string path = Core::ExportChromeTrace(range.first, range.count);
				if (path.empty())
					throw std::runtime_error("Export failed: " + Core::GetStatusMessage());
				json result = FileResult(path);
				result["frames"] = range.count;
				reply.Ok(result);
			});
	}
}

#endif // RS_PROFILER_ENABLED
