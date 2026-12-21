#include "PreCompiled.h"
#include "Profiler/Profiler.h"

#if RS_PROFILER_ENABLED

#include "Profiler/ProfilerCore.h"
#include "Profiler/ProfilerTimers.h"
#include "Profiler/ProfilerCPU.h"
#include "Profiler/ProfilerGPU.h"
#include "Profiler/ProfilerCounters.h"
#include "Profiler/ProfilerCapture.h"
#include "Profiler/ProfilerOverlay.h"
#include "Profiler/ProfilerRemote.h"

#include "Core/Input.h"
#include "Core/Console.h"
#include "Core/Config.h"
#include "Core/LaunchArguments.h"
#include "Render/ImGuiRenderer.h"
#include "Utils/Misc/StringUtils.h"

#include <thread>
#include <filesystem>
#include <algorithm>

namespace RS::Profiler
{
	namespace
	{
		constexpr const char* InputOwner = "Profiler";

		class LiveDataSource : public IProfilerDataSource
		{
		public:
			LiveDataSource(const FrameRing& ring, const Meta& meta, const StatsDB& stats) : m_Ring(ring), m_Meta(meta), m_Stats(stats) {}
			const Meta& GetMeta() const override { return m_Meta; }
			size_t GetFrameCount() const override { return m_Ring.Size(); }
			const FrameRecord& GetFrame(size_t index) const override { return *m_Ring.At(index); }
			const StatsDB& GetStats() const override { return m_Stats; }
			bool IsLive() const override { return true; }
			const std::string& GetName() const override { return m_Name; }
		private:
			const FrameRing& m_Ring;
			const Meta& m_Meta;
			const StatsDB& m_Stats;
			std::string m_Name = "Live";
		};

		struct State
		{
			bool initialized = false;
			ProfilerDesc desc;

			uint64 frameIndex = 0;
			std::atomic<bool> gpuFramesExternal = false;	// The renderer calls BeginGpuFrame/EndGpuFrame.
			uint64 frameBegin = 0;
			uint64 lastFrameEnd = 0;
			bool inFrame = false;

			Meta meta;
			uint64 metaVersion = 0;			// Increases when any table changed.
			uint64 timerVersion = ~0ull;
			uint64 threadVersion = ~0ull;
			uint64 counterVersion = ~0ull;

			FrameRing ring;
			StatsDB stats;
			std::deque<FrameRef> awaitingGpu;	// Frames whose GPU results have not arrived, oldest first.
			uint32 lastGpuOverflow = 0;

			std::unique_ptr<LiveDataSource> pLiveSource;
			std::unique_ptr<SnapshotDataSource> pFrozen;
			std::unique_ptr<SnapshotDataSource> pLoaded;
			bool frozen = false;

			Capture::Writer writer;
			uint32 recordFramesLeft = 0;
			bool recordLimited = false;
			std::thread saveThread;
			std::atomic<bool> saving = false;

			Overlay overlay;
			std::string pendingLoadPath;
			std::string statusMessage;
		};

		State& GetState()
		{
			static State s_State;
			return s_State;
		}

		void RefreshMeta()
		{
			State& state = GetState();
			bool changed = false;
			if (const uint64 v = Timers::GetVersion(); v != state.timerVersion)
			{
				state.timerVersion = v;
				Timers::FillMeta(state.meta);
				changed = true;
			}
			if (const uint64 v = CPU::GetVersion(); v != state.threadVersion)
			{
				state.threadVersion = v;
				CPU::FillMeta(state.meta);
				changed = true;
			}
			if (const uint64 v = Counters::GetVersion(); v != state.counterVersion)
			{
				state.counterVersion = v;
				Counters::FillMeta(state.meta);
				changed = true;
			}
			if (changed)
				state.metaVersion++;
		}

		std::vector<std::string> SplitList(const std::string& s)
		{
			std::vector<std::string> result;
			size_t start = 0;
			while (start <= s.size())
			{
				const size_t end = s.find(';', start);
				const std::string item = s.substr(start, end == std::string::npos ? std::string::npos : end - start);
				if (!item.empty())
					result.push_back(item);
				if (end == std::string::npos)
					break;
				start = end + 1;
			}
			return result;
		}

		std::string JoinList(const std::vector<std::string>& items)
		{
			std::string result;
			for (const std::string& item : items)
			{
				if (!result.empty())
					result += ';';
				result += item;
			}
			return result;
		}

		template<typename T>
		T FetchSetting(const std::string& key, T defaultValue)
		{
			// A value of another type (for example edited by hand) falls back to the default instead of asserting.
			if (!Config::Map.IsOfType<T>(key))
				return defaultValue;
			return (T)*Config::Map.GetIfExists(key);
		}

		std::string FetchStringSetting(const std::string& key)
		{
			if (!Config::Map.IsOfType<std::string>(key))
				return {};
			return (std::string&)*Config::Map.GetIfExists(key);
		}

		void LoadSettings()
		{
			State& state = GetState();
			OverlaySettings& s = state.overlay.GetSettings();
			s.opacity = std::clamp(FetchSetting<float>("Profiler/Opacity", s.opacity), 0.1f, 1.f);
			s.referenceMs = std::max(1.f, FetchSetting<float>("Profiler/ReferenceMs", s.referenceMs));
			s.showFps = FetchSetting<bool>("Profiler/ShowFps", s.showFps);
			s.vividColors = FetchSetting<bool>("Profiler/VividColors", s.vividColors);
			s.mode = std::clamp((int)FetchSetting<uint32>("Profiler/Mode", (uint32)s.mode), 0, (int)Overlay::Mode::Count - 1);
			s.pinnedTimers = SplitList(FetchStringSetting("Profiler/PinnedTimers"));
			s.pinnedCounters = SplitList(FetchStringSetting("Profiler/PinnedCounters"));
			s.disabledGroups = SplitList(FetchStringSetting("Profiler/DisabledGroups"));
			s.threadOrder = SplitList(FetchStringSetting("Profiler/ThreadOrder"));
			s.hiddenThreads = SplitList(FetchStringSetting("Profiler/HiddenThreads"));
			for (const std::string& entry : SplitList(FetchStringSetting("Profiler/Thresholds")))
			{
				const size_t eq = entry.rfind('=');
				if (eq != std::string::npos)
					s.thresholdsMs[entry.substr(0, eq)] = (float)std::atof(entry.substr(eq + 1).c_str());
			}

			const uint32 window = FetchSetting<uint32>("Profiler/StatsWindow", state.desc.statsWindow);
			const float alpha = FetchSetting<float>("Profiler/EmaAlpha", state.desc.emaAlpha);
			const uint32 history = FetchSetting<uint32>("Profiler/History", state.desc.frameHistory);
			state.desc.statsWindow = std::clamp(window, 1u, 100000u);
			state.desc.emaAlpha = std::clamp(alpha, 0.001f, 1.f);
			state.desc.frameHistory = std::clamp(history, 16u, 100000u);
		}

		void SaveSettings()
		{
			State& state = GetState();
			const OverlaySettings& s = state.overlay.GetSettings();
			Config::Map["Profiler/Opacity"] = s.opacity;
			Config::Map["Profiler/ReferenceMs"] = s.referenceMs;
			Config::Map["Profiler/ShowFps"] = s.showFps;
			Config::Map["Profiler/VividColors"] = s.vividColors;
			Config::Map["Profiler/Mode"] = (uint32)s.mode;
			Config::Map["Profiler/PinnedTimers"] = JoinList(s.pinnedTimers);
			Config::Map["Profiler/PinnedCounters"] = JoinList(s.pinnedCounters);
			Config::Map["Profiler/DisabledGroups"] = JoinList(s.disabledGroups);
			Config::Map["Profiler/ThreadOrder"] = JoinList(s.threadOrder);
			Config::Map["Profiler/HiddenThreads"] = JoinList(s.hiddenThreads);
			std::vector<std::string> thresholds;
			for (const auto& [key, value] : s.thresholdsMs)
				thresholds.push_back(std::format("{}={}", key, value));
			Config::Map["Profiler/Thresholds"] = JoinList(thresholds);
			Config::Map["Profiler/StatsWindow"] = state.desc.statsWindow;
			Config::Map["Profiler/EmaAlpha"] = state.desc.emaAlpha;
			Config::Map["Profiler/History"] = state.desc.frameHistory;
		}

		void PrintLine(const std::string& line)
		{
			RS_LOG_INFO("{}", line);
			Console::Get()->Print(line.c_str());
		}

		void PrintStats(const std::string& filter)
		{
			State& state = GetState();
			const Meta& meta = state.meta;
			PrintLine(std::format("{:<40} {:>9} {:>9} {:>9} {:>9} {:>9} {:>9} {:>7}", "Timer", "Last", "Avg", "Min", "Max", "EMA", "ExclAvg", "Calls"));
			for (const GroupInfo& group : meta.groups)
			{
				for (TimerId id : group.timers)
				{
					const TimerInfo& timer = meta.timers[id];
					const std::string fullName = std::format("{}/{}{}", timer.group, timer.name, timer.type == TimerType::GPU ? " [GPU]" : "");
					if (!filter.empty() && Utils::ToLower(fullName).find(Utils::ToLower(filter)) == std::string::npos)
						continue;
					const TimerStatsView v = state.stats.Get(id);
					if (!v.ran)
						continue;
					auto ms = [&](double ticks) { return meta.TicksToMs(ticks); };
					PrintLine(std::format("{:<40} {:>9.3f} {:>9.3f} {:>9.3f} {:>9.3f} {:>9.3f} {:>9.3f} {:>7.1f}",
						fullName.substr(0, 40), ms(v.last), ms(v.avg), ms(v.min), ms(v.max), ms(v.ema), ms(v.exclusiveAvg), v.callsAvg));
				}
			}
		}

		void RegisterConsoleCommands()
		{
			static bool s_Registered = false;
			if (s_Registered)
				return;
			s_Registered = true;

			Console* pConsole = Console::Get();
			using FuncArgs = Console::FuncArgs;
			pConsole->AddFunction("profiler.reset", [](FuncArgs args) -> bool
				{
					if (args.empty())
					{
						ResetStats();
						PrintLine("Profiler: reset all timer stats.");
						return true;
					}
					const std::string name = args[0].name;
					const Meta& meta = GetState().meta;
					bool found = false;
					for (const GroupInfo& group : meta.groups)
					{
						if (group.name == name)
						{
							ResetGroup(name.c_str());
							found = true;
							break;
						}
					}
					if (!found)
					{
						// "Group/Name" or just "Name".
						const size_t slash = name.find('/');
						const TimerId id = slash == std::string::npos ? meta.FindTimer("", name) : meta.FindTimer(name.substr(0, slash), name.substr(slash + 1));
						if (id != InvalidTimerId)
						{
							ResetStats(id);
							found = true;
						}
					}
					PrintLine(found ? std::format("Profiler: reset '{}'.", name) : std::format("Profiler: no timer or group named '{}'.", name));
					return found;
				}, Console::Flag::NONE, "Reset the profiler stats.\nprofiler.reset             All timers.\nprofiler.reset <group>     All timers of a group.\nprofiler.reset <timer>     One timer (Name or Group/Name).");

			pConsole->AddFunction("profiler.ui", [](FuncArgs args) -> bool
				{
					if (!ImGuiRenderer::Get()->IsInitialized())
					{
						PrintLine("Profiler: the overlay needs ImGuiRenderer.");
						return false;
					}
					Overlay& overlay = GetState().overlay;
					if (args.empty())
					{
						overlay.OnToggleKey(false);
						return true;
					}
					const std::string visibility = Utils::ToLower(args[0].name);
					if (visibility == "full")
						overlay.SetVisibility(Overlay::Visibility::Full);
					else if (visibility == "hud")
						overlay.SetVisibility(Overlay::Visibility::Hud);
					else if (visibility == "close")
						overlay.SetVisibility(Overlay::Visibility::Closed);
					else
					{
						PrintLine("Profiler: profiler.ui takes full, hud or close.");
						return false;
					}
					return true;
				}, Console::Flag::NONE, "Open or close the profiler overlay.\nprofiler.ui           Toggle the fullscreen overlay (same as PAUSE).\nprofiler.ui full      Open it fullscreen. The game gets no input while it is open.\nprofiler.ui hud       Show the compact HUD.\nprofiler.ui close     Close it.");

			pConsole->AddFunction("profiler.window", [](FuncArgs args) -> bool
				{
					if (args.empty() || !(args[0].type & Console::FuncArg::TypeFlag::Int) || args[0].types.i32 <= 0)
						return false;
					SetStatsWindow((uint32)args[0].types.i32);
					PrintLine(std::format("Profiler: stats window is {} frames.", args[0].types.i32));
					return true;
				}, Console::Flag::NONE, "profiler.window <frames>: frames in the Avg/Min/Max window.");

			pConsole->AddFunction("profiler.freeze", [](FuncArgs) -> bool
				{
					SetFrozen(!IsFrozen());
					PrintLine(IsFrozen() ? "Profiler: frozen." : "Profiler: unfrozen.");
					return true;
				}, Console::Flag::NONE, "Freeze or unfreeze the profiler view. Collection keeps running.");

			pConsole->AddFunction("profiler.capture", [](FuncArgs args) -> bool
				{
					uint32 frames = 300;
					if (!args.empty() && (args[0].type & Console::FuncArg::TypeFlag::Int) && args[0].types.i32 > 0)
						frames = (uint32)args[0].types.i32;
					return StartRecording(frames);
				}, Console::Flag::NONE, "profiler.capture <frames>: record the next N frames to Temp/Profiles.");

			pConsole->AddFunction("profiler.save", [](FuncArgs args) -> bool
				{
					uint32 frames = 0;
					if (!args.empty() && (args[0].type & Console::FuncArg::TypeFlag::Int) && args[0].types.i32 > 0)
						frames = (uint32)args[0].types.i32;
					return !SaveLastFrames(frames).empty();
				}, Console::Flag::NONE, "profiler.save [frames]: save the last N frames in memory (all if left out) to Temp/Profiles.");

			pConsole->AddFunction("profiler.load", [](FuncArgs args) -> bool
				{
					if (args.empty() || args[0].name.empty())
						return false;
					return LoadCapture(args[0].name);
				}, Console::Flag::NONE, "profiler.load <path>: open a .rsprof file in the overlay.");

			pConsole->AddFunction("profiler.group", [](FuncArgs args) -> bool
				{
					if (args.empty() || args[0].name.empty())
						return false;
					const std::string group = args[0].name;
					bool on = true;
					if (args.size() > 1)
						on = args[1].name == "on" || ((args[1].type & Console::FuncArg::TypeFlag::Bool) && args[1].types.b) || ((args[1].type & Console::FuncArg::TypeFlag::Int) && args[1].types.i32 != 0);
					else if (args[0].type & Console::FuncArg::TypeFlag::Int)
						on = args[0].types.i32 != 0;
					else if (args[0].type & Console::FuncArg::TypeFlag::Bool)
						on = args[0].types.b;
					std::vector<std::string>& disabled = GetState().overlay.GetSettings().disabledGroups;
					disabled.erase(std::remove(disabled.begin(), disabled.end(), group), disabled.end());
					if (!on)
						disabled.push_back(group);
					PrintLine(std::format("Profiler: group '{}' is {}.", group, on ? "shown" : "hidden"));
					return true;
				}, Console::Flag::NONE, "profiler.group <name> on|off: show or hide a group in the overlay.");

			pConsole->AddFunction("profiler.stats", [](FuncArgs args) -> bool
				{
					PrintStats(args.empty() ? std::string() : args[0].name);
					return true;
				}, Console::Flag::NONE, "profiler.stats [filter]: print the per timer stats (ms) to the console and the log.");

			// ---- Argument suggestions ----
			using Args = std::vector<std::string>;
			auto groupNames = []()
				{
					std::vector<std::string> names;
					for (const GroupInfo& group : GetState().meta.groups)
						names.push_back(group.name);
					return names;
				};
			// Groups first, then "Group/Name" of every timer.
			auto groupsAndTimers = [groupNames](const Args& args)
				{
					std::vector<std::string> names;
					if (!args.empty())
						return names;
					names = groupNames();
					for (const TimerInfo& timer : GetState().meta.timers)
					{
						std::string name = timer.group + "/" + timer.name;
						if (std::find(names.begin(), names.end(), name) == names.end()) // CPU and GPU timers can share a name.
							names.push_back(std::move(name));
					}
					return names;
				};
			pConsole->SetArgSuggestions("profiler.ui", { "full", "hud", "close" });
			pConsole->SetArgSuggestions("profiler.reset", groupsAndTimers);
			pConsole->SetArgSuggestions("profiler.stats", groupsAndTimers);
			pConsole->SetArgSuggestions("profiler.group", [groupNames](const Args& args)
				{
					if (args.empty())
						return groupNames();
					return args.size() == 1 ? std::vector<std::string>{ "on", "off" } : std::vector<std::string>();
				});
			pConsole->SetArgSuggestions("profiler.load", [](const Args& args)
				{
					// The captures in the profile folder, newest first.
					std::vector<std::string> paths;
					if (!args.empty())
						return paths;
					std::error_code error;
					std::vector<std::filesystem::directory_entry> files;
					for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(Capture::GetCaptureDirectory(), error))
						if (entry.path().extension() == ".rsprof")
							files.push_back(entry);
					std::sort(files.begin(), files.end(), [](const auto& a, const auto& b)
						{
							std::error_code e;
							return a.last_write_time(e) > b.last_write_time(e);
						});
					for (const std::filesystem::directory_entry& file : files)
						paths.push_back(std::filesystem::absolute(file.path()).lexically_normal().generic_string()); // An argument cannot start with a dot.
					return paths;
				});
		}

		void OnFrameCompleted(const FrameRef& pFrame)
		{
			State& state = GetState();
			if (!state.writer.IsRecording())
				return;
			state.writer.Submit(pFrame, state.meta, state.metaVersion);
			if (state.recordLimited && state.recordFramesLeft > 0 && --state.recordFramesLeft == 0)
				StopRecording();
			else if (state.writer.HitSizeLimit())
			{
				RS_LOG_WARNING("[Profiler] The recording reached its size limit and was stopped.");
				StopRecording();
			}
		}

		void ProcessGpuResults(bool wait)
		{
			State& state = GetState();
			// Only frames whose record exists: the render thread may finish the GPU work of a frame before EndFrame.
			for (GPU::CompletedFrame& completed : GPU::TakeCompletedFrames(wait, state.frameIndex))
			{
				auto it = std::find_if(state.awaitingGpu.begin(), state.awaitingGpu.end(), [&](const FrameRef& f) { return f->frameIndex == completed.frameIndex; });
				if (it == state.awaitingGpu.end())
					continue;
				FrameRecord& frame = **it;
				const size_t oldBytes = frame.GetMemorySize();
				frame.gpu = std::move(completed.data);
				frame.gpuPending = false;
				state.lastGpuOverflow = frame.gpu.overflow;
				BuildFrameSamples(frame, state.meta, false, true);
				if (frame.gpu.valid)
					state.stats.AddFrame(TimerType::GPU, frame.samples, state.meta);
				if (state.ring.Find(frame.frameIndex) == &frame)
					state.ring.OnFrameResized(oldBytes, frame.GetMemorySize());
			}

			// Frames are complete in order. A frame that waits too long is given up (the device might be lost).
			while (!state.awaitingGpu.empty())
			{
				FrameRef pFront = state.awaitingGpu.front();
				const bool tooOld = state.frameIndex > pFront->frameIndex + 64;
				if (pFront->gpuPending && !tooOld)
					break;
				pFront->gpuPending = false;
				state.awaitingGpu.pop_front();
				OnFrameCompleted(pFront);
			}
		}

		std::unique_ptr<SnapshotDataSource> MakeSnapshot()
		{
			State& state = GetState();
			auto pSnapshot = std::make_unique<SnapshotDataSource>();
			pSnapshot->meta = state.meta;
			pSnapshot->frames.reserve(state.ring.Size());
			for (size_t i = 0; i < state.ring.Size(); ++i)
				pSnapshot->frames.push_back(state.ring.At(i));
			*pSnapshot->pStats = state.stats;
			pSnapshot->name = "Frozen";
			return pSnapshot;
		}

		void JoinSaveThread()
		{
			State& state = GetState();
			if (state.saveThread.joinable())
				state.saveThread.join();
		}
	}

	// ======================================================= Engine hooks =======================================================
	void Init(const ProfilerDesc& desc)
	{
		State& state = GetState();
		if (state.initialized)
			Release();

		state.desc = desc;
		if (desc.loadSettings)
			LoadSettings();

		state.frameIndex = 0;
		state.frameBegin = 0;
		state.lastFrameEnd = 0;
		state.inFrame = false;
		state.meta = Meta{};
		state.meta.ticksPerSecond = GetTicksPerSecond();
		state.timerVersion = state.threadVersion = state.counterVersion = ~0ull;
		state.ring.Clear();
		state.ring.Configure(state.desc.frameHistory, state.desc.memoryBudget);
		state.stats = StatsDB{};
		state.stats.Configure(state.desc.statsWindow, state.desc.emaAlpha);
		state.awaitingGpu.clear();
		state.pFrozen.reset();
		state.pLoaded.reset();
		state.frozen = false;
		state.pLiveSource = std::make_unique<LiveDataSource>(state.ring, state.meta, state.stats);

		CPU::Init(state.desc.threadLogCapacity);
		Internal::g_Collecting.store(true);
		SetThreadName("Main");

		state.meta.frameCpuTimer = RegisterTimer("Frame", "CPU", 0x5BA55B, TimerType::CPU);
		state.meta.frameGpuTimer = RegisterTimer("Frame", "GPU", 0xC0703C, TimerType::GPU);
		Counters::InitSystemCounters();

		if (state.desc.enableGPU)
			GPU::Init(state.desc.gpuQueryCapacity);

		if (state.desc.enableOverlay)
		{
			Input::Get()->AlwaysListenToKey(Key::PAUSE);
			Input::Get()->AllowDuringCapture(Key::PAUSE);
		}
		if (state.desc.registerConsoleCommands)
			RegisterConsoleCommands();
		if (state.desc.registerRemoteCommands)
			RegisterRemoteCommands();

		if (LaunchArguments::Contains(LaunchParams::profile))
		{
			std::vector<std::string> args = LaunchArguments::GetArgs(LaunchParams::profile);
			if (!args.empty())
				state.pendingLoadPath = args[0];
		}

		RefreshMeta();
		state.initialized = true;
		RS_LOG_INFO("[Profiler] Initialized. Press PAUSE for the overlay, Shift+PAUSE for the HUD.");
	}

	void Release()
	{
		State& state = GetState();
		if (!state.initialized)
			return;

		if (state.desc.loadSettings)
			SaveSettings();

		if (Input::Get()->GetExclusiveCaptureOwner() == InputOwner)
			Input::Get()->EndExclusiveCapture(InputOwner);
		state.overlay.SetVisibility(Overlay::Visibility::Closed);

		ProcessGpuResults(true);
		StopRecording();
		JoinSaveThread();

		Internal::g_Collecting.store(false);
		GPU::Release();
		CPU::Release();
		state.awaitingGpu.clear();
		state.ring.Clear();
		state.pFrozen.reset();
		state.pLoaded.reset();
		state.pLiveSource.reset();
		state.initialized = false;
	}

	bool IsInitialized()
	{
		return GetState().initialized;
	}

	void BeginFrame()
	{
		State& state = GetState();
		if (!state.initialized)
			return;
		if (state.inFrame)
			EndFrame();

		state.frameBegin = state.lastFrameEnd != 0 ? state.lastFrameEnd : GetTicks();
		state.inFrame = true;
		if (!state.gpuFramesExternal)
			GPU::BeginFrame(state.frameIndex);
	}

	uint64 GetFrameIndex()
	{
		return GetState().frameIndex;
	}

	void SetGpuFramesExternal(bool external)
	{
		GetState().gpuFramesExternal = external;
	}

	void BeginGpuFrame(uint64 frameIndex)
	{
		if (GetState().initialized)
			GPU::BeginFrame(frameIndex);
	}

	void EndGpuFrame()
	{
		if (GetState().initialized)
			GPU::EndFrame();
	}

	void Update()
	{
		State& state = GetState();
		if (!state.initialized || !state.desc.enableOverlay)
			return;

		Input* pInput = Input::Get().get();
		const bool imguiReady = ImGuiRenderer::Get()->IsInitialized();

		if (!state.pendingLoadPath.empty() && imguiReady)
		{
			const std::string path = state.pendingLoadPath;
			state.pendingLoadPath.clear();
			if (LoadCapture(path))
				state.overlay.SetVisibility(Overlay::Visibility::Full);
		}

		if (pInput->IsKeyClicked(Key::PAUSE))
		{
			if (!imguiReady)
			{
				RS_LOG_WARNING_ONCE_IF(true, "[Profiler] The overlay needs ImGuiRenderer. Call ImGuiRenderer::Init and Render in the application.");
			}
			else
				state.overlay.OnToggleKey((pInput->GetKeyMods(Key::PAUSE) & Input::ModFlag::SHIFT) != 0);
		}

		// The fullscreen overlay owns the input. The capture follows the visibility (also when ESC closed it).
		const bool wantCapture = state.overlay.GetVisibility() == Overlay::Visibility::Full && imguiReady;
		const bool hasCapture = pInput->GetExclusiveCaptureOwner() == InputOwner;
		if (wantCapture && !hasCapture)
		{
			if (!pInput->BeginExclusiveCapture(InputOwner))
				state.overlay.SetVisibility(Overlay::Visibility::Closed);
		}
		else if (!wantCapture && hasCapture)
			pInput->EndExclusiveCapture(InputOwner);

		if (state.overlay.NeedsDraw() && imguiReady)
			ImGuiRenderer::Get()->Draw([]() { GetState().overlay.Draw(); });
	}

	void EndFrame()
	{
		State& state = GetState();
		if (!state.initialized || !state.inFrame)
			return;

		const uint64 now = GetTicks();
		state.inFrame = false;
		state.lastFrameEnd = now;

		// The frame is closed. The work below shows up at the start of the next frame.
		RS_PROFILE_SCOPE_G("Profiler", "EndFrame", 0x808080);

		auto pFrame = std::make_shared<FrameRecord>();
		pFrame->frameIndex = state.frameIndex;
		pFrame->cpuBegin = state.frameBegin;
		pFrame->cpuEnd = now;

		if (!state.gpuFramesExternal)
			GPU::EndFrame();
		CPU::CollectFrame(*pFrame);
		Counters::UpdateSystemCounters(state.ring.GetMemoryUsage());
		Counters::Sample(pFrame->counters);
		RefreshMeta();

		BuildFrameSamples(*pFrame, state.meta, true, false);
		state.stats.AddFrame(TimerType::CPU, pFrame->samples, state.meta);

		pFrame->gpuPending = GPU::IsEnabled();
		state.ring.Push(pFrame);
		state.awaitingGpu.push_back(pFrame);
		state.frameIndex++;

		ProcessGpuResults(false);
	}

	// ========================================================= Stats =========================================================
	void ResetStats()
	{
		State& state = GetState();
		state.stats.Reset();
		if (state.pFrozen)
			state.pFrozen->pStats->Reset();
		if (state.pLoaded)
			state.pLoaded->pStats->Reset();
	}

	void ResetStats(TimerId timer)
	{
		State& state = GetState();
		state.stats.Reset(timer);
		if (state.pFrozen)
			state.pFrozen->pStats->Reset(timer);
		if (state.pLoaded)
			state.pLoaded->pStats->Reset(timer);
	}

	void ResetGroup(const char* pGroup)
	{
		State& state = GetState();
		const std::string name = pGroup ? pGroup : "";
		auto resetIn = [&](const Meta& meta)
		{
			for (const GroupInfo& group : meta.groups)
				if (group.name == name)
					for (TimerId id : group.timers)
						ResetStats(id);
		};
		resetIn(state.meta);
	}

	void SetStatsWindow(uint32 frames)
	{
		State& state = GetState();
		state.desc.statsWindow = std::max(1u, frames);
		state.stats.Configure(state.desc.statsWindow, state.desc.emaAlpha);
	}

	// ======================================================== Overlay ========================================================
	bool IsOverlayOpen()
	{
		return GetState().overlay.GetVisibility() == Overlay::Visibility::Full;
	}

	bool IsCapturingInput()
	{
		return Input::Get()->GetExclusiveCaptureOwner() == InputOwner;
	}

	void SetFrozen(bool frozen)
	{
		State& state = GetState();
		if (state.frozen == frozen)
			return;
		state.frozen = frozen;
		state.pFrozen = frozen ? MakeSnapshot() : nullptr;
	}

	bool IsFrozen()
	{
		return GetState().frozen;
	}

	// ======================================================== Capture ========================================================
	std::string SaveLastFrames(uint32 frameCount)
	{
		State& state = GetState();
		if (!state.initialized)
			return {};

		// Only frames with their GPU results: those are never changed again, so the save thread can read them.
		std::vector<FrameRef> frames;
		for (size_t i = 0; i < state.ring.Size(); ++i)
			if (!state.ring.At(i)->gpuPending)
				frames.push_back(state.ring.At(i));
		if (frameCount > 0 && frames.size() > frameCount)
			frames.erase(frames.begin(), frames.end() - frameCount);
		if (frames.empty())
		{
			Core::SetStatusMessage("Nothing to save yet.");
			return {};
		}

		const std::string path = Capture::MakeCapturePath();
		JoinSaveThread();
		state.saving = true;
		state.saveThread = std::thread([path, frames = std::move(frames), meta = state.meta]()
			{
				struct ClearSaving { ~ClearSaving() { GetState().saving = false; } } clearSaving;
				RS_PROFILE_THREAD("ProfilerWriter");
				RS_PROFILE_SCOPE_G("Profiler", "Save Capture", 0);
				std::string error;
				if (Capture::WriteFile(path, meta, frames, &error))
					RS_LOG_INFO("[Profiler] Saved {} frames to '{}'.", frames.size(), path);
				else
					RS_LOG_ERROR("[Profiler] Saving failed: {}", error);
			});
		Core::SetStatusMessage(std::format("Saving to {}", path));
		return path;
	}

	bool StartRecording(uint32 frameCount)
	{
		State& state = GetState();
		if (!state.initialized)
			return false;
		StopRecording();
		const std::string path = Capture::MakeCapturePath(frameCount > 0 ? std::format("_{}f", frameCount) : "");
		if (!state.writer.Start(path, state.meta))
		{
			Core::SetStatusMessage("Could not start the recording. See the log.");
			return false;
		}
		state.recordLimited = frameCount > 0;
		state.recordFramesLeft = frameCount;
		Core::SetStatusMessage(std::format("Recording to {}", path));
		RS_LOG_INFO("[Profiler] Recording {} to '{}'.", frameCount > 0 ? std::format("{} frames", frameCount) : std::string("until stopped"), path);
		return true;
	}

	void StopRecording()
	{
		State& state = GetState();
		if (!state.writer.IsRecording())
			return;
		state.writer.Stop();
		state.recordFramesLeft = 0;
		state.recordLimited = false;
		Core::SetStatusMessage(std::format("Saved {}", state.writer.GetPath()));
	}

	bool IsRecording()
	{
		return GetState().writer.IsRecording();
	}

	bool LoadCapture(const std::string& path)
	{
		State& state = GetState();
		Capture::ReadResult result;
		if (!Capture::ReadFile(path, result))
		{
			RS_LOG_ERROR("[Profiler] {}", result.error);
			Core::SetStatusMessage(result.error);
			return false;
		}
		auto pSource = std::make_unique<SnapshotDataSource>();
		pSource->meta = std::move(result.meta);
		pSource->frames = std::move(result.frames);
		pSource->name = std::filesystem::path(path).filename().string() + (result.truncated ? " (truncated)" : "");
		pSource->RebuildStats(state.desc.emaAlpha);
		state.pLoaded = std::move(pSource);
		state.overlay.OnFileLoaded();
		Core::SetStatusMessage(std::format("Loaded {} frames from {}", state.pLoaded->frames.size(), path));
		RS_LOG_INFO("[Profiler] Loaded {} frames from '{}'{}.", state.pLoaded->frames.size(), path, result.truncated ? " (the file is truncated)" : "");
		return true;
	}

	// ========================================================== Core ==========================================================
	namespace Core
	{
		const IProfilerDataSource& GetViewSource()
		{
			State& state = GetState();
			if (state.pLoaded)
				return *state.pLoaded;
			if (state.pFrozen)
				return *state.pFrozen;
			return *state.pLiveSource;
		}

		const IProfilerDataSource& GetLiveSource() { return *GetState().pLiveSource; }

		StatsDB& GetViewStats()
		{
			State& state = GetState();
			if (state.pLoaded)
				return *state.pLoaded->pStats;
			if (state.pFrozen)
				return *state.pFrozen->pStats;
			return state.stats;
		}

		bool IsViewingFile() { return GetState().pLoaded != nullptr; }
		void CloseFile() { GetState().pLoaded.reset(); }
		const ProfilerDesc& GetDesc() { return GetState().desc; }
		uint32 GetStatsWindow() { return GetState().desc.statsWindow; }
		float GetEmaAlpha() { return GetState().desc.emaAlpha; }

		void SetEmaAlpha(float alpha)
		{
			State& state = GetState();
			state.desc.emaAlpha = std::clamp(alpha, 0.001f, 1.f);
			state.stats.SetEmaAlpha(state.desc.emaAlpha);
		}

		uint32 GetHistoryLength() { return GetState().desc.frameHistory; }

		void SetHistoryLength(uint32 frames)
		{
			State& state = GetState();
			state.desc.frameHistory = std::max(16u, frames);
			state.ring.Configure(state.desc.frameHistory, state.desc.memoryBudget);
		}

		uint64 GetHistoryMemory() { return GetState().ring.GetMemoryUsage(); }
		bool IsGpuEnabled() { return GPU::IsEnabled(); }
		uint32 GetDroppedEvents() { return CPU::GetDroppedEventCount(); }
		uint32 GetGpuOverflow() { return GetState().lastGpuOverflow; }
		uint64 GetRecordingBytes() { return GetState().writer.GetBytesWritten(); }
		uint32 GetRecordingFrames() { return GetState().writer.GetFramesWritten(); }
		uint32 GetRecordingFramesLeft() { return GetState().recordLimited ? GetState().recordFramesLeft : 0; }
		std::string GetRecordingPath() { return GetState().writer.GetPath(); }

		std::string ExportChromeTrace(size_t first, size_t count)
		{
			const std::string path = Capture::MakeCapturePath("_trace");
			const std::string jsonPath = path.substr(0, path.size() - std::string(Capture::FileExtension).size()) + ".json";
			std::string error;
			if (!Capture::ExportChromeTrace(jsonPath, GetViewSource(), first, count, &error))
			{
				SetStatusMessage(error);
				RS_LOG_ERROR("[Profiler] Chrome trace export failed: {}", error);
				return {};
			}
			SetStatusMessage(std::format("Exported {}", jsonPath));
			RS_LOG_INFO("[Profiler] Exported a Chrome trace to '{}'. Open it in https://ui.perfetto.dev or chrome://tracing.", jsonPath);
			return jsonPath;
		}

		bool IsSaving() { return GetState().saving.load(); }
		uint64 GetNextFrameIndex() { return GetState().frameIndex; }
		Overlay& GetOverlay() { return GetState().overlay; }

		const std::string& GetStatusMessage() { return GetState().statusMessage; }
		void SetStatusMessage(const std::string& message) { GetState().statusMessage = message; }
	}
}

#endif // RS_PROFILER_ENABLED
