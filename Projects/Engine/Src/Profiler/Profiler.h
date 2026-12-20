#pragma once

/*
	RS Profiler: CPU, GPU and memory profiler with a MicroProfile-style overlay (press PAUSE).
	This is the only profiler header gameplay code needs to include. Full docs: Docs/Profiler.md.

	CPU
		RS_PROFILE_FUNCTION();							// Timer named after the function, group "Default".
		RS_PROFILE_SCOPE("Name");						// Group "Default".
		RS_PROFILE_SCOPE_G("Group", "Name", 0xRRGGBB);	// Explicit group and color (0 = color from the name).
		RS_PROFILE_DEFINE(var, "Group", "Name", color);	// Declare once (namespace scope), then:
		RS_PROFILE_SCOPE_VAR(var);						// in hot code.
		RS_PROFILE_THREAD("Audio");						// Name the current thread (also sets the OS thread name).

	GPU (also emits BeginEvent/EndEvent, so RenderDoc and PIX keep their markers)
		RS_PROFILE_GPU_SCOPE(context, "Draw GBuffer");
		RS_PROFILE_GPU_SCOPE_G(context, "Group", "Name", color);

	Counters
		RS_PROFILE_COUNTER_SET("Render/DrawCalls", value);		// Absolute value, kept until changed.
		RS_PROFILE_COUNTER_ADD("Render/DrawCalls", 1);			// Adds to the absolute value.
		RS_PROFILE_FRAME_COUNTER_ADD("Render/DrawCalls", 1);	// Per frame: reset to 0 after each frame.

	Everything compiles out when RS_PROFILER_ENABLED is 0 (Production).
*/

#include "Profiler/ProfilerTypes.h"

#include <atomic>
#include <memory>

namespace RS::RHI { class CommandContext; }

#define RS_PROFILER_CONCAT_INNER(a, b) a##b
#define RS_PROFILER_CONCAT(a, b) RS_PROFILER_CONCAT_INNER(a, b)
#define RS_PROFILER_UNIQUE(name) RS_PROFILER_CONCAT(name, __LINE__)

#if RS_PROFILER_ENABLED

namespace RS::Profiler
{
	struct ProfilerDesc
	{
		uint32 frameHistory = 1024;			// Completed frames kept in memory.
		uint64 memoryBudget = 64ull << 20;	// Bytes the frame history may use. The oldest frames are evicted first.
		uint32 statsWindow = 120;			// Frames in the Avg/Min/Max window.
		float emaAlpha = 0.05f;				// Running average: ema += alpha * (x - ema).
		uint32 threadLogCapacity = 1u << 16;// Events per thread between two EndFrame calls (power of two).
		bool enableGPU = true;				// GPU timing (needs the RHI device).
		uint32 gpuQueryCapacity = 4096;		// Timestamp queries per queue and frame.
		bool enableOverlay = true;			// PAUSE toggles the overlay (needs ImGuiRenderer).
		bool loadSettings = true;			// Read and write the overlay settings in Config.
		bool registerConsoleCommands = true;// profiler.* console commands.
		bool registerRemoteCommands = true;	// profiler.* remote control commands (EngineMCP).
	};

	// ----------------------------------------------------- Engine hooks -----------------------------------------------------
	// Called by EngineLoop. Applications do not need to call these.
	void Init(const ProfilerDesc& desc = {});
	void Release();
	bool IsInitialized();
	void BeginFrame();
	// Reads the toggle keys and queues the overlay for ImGuiRenderer. Call after Input::PreUpdate and before the app draws.
	void Update();
	void EndFrame();
	// The index of the frame the game thread is in (the frame EndFrame closes).
	uint64 GetFrameIndex();
	// Renderer hooks. With a render thread the GPU work of a frame is recorded after the game thread ended the frame, so
	// the renderer brackets it: SetGpuFramesExternal(true) once, then BeginGpuFrame(index of the game frame) and
	// EndGpuFrame around the GPU work of each frame, on the render thread. Without it BeginFrame/EndFrame do this.
	void SetGpuFramesExternal(bool external);
	void BeginGpuFrame(uint64 frameIndex);
	void EndGpuFrame();

	// -------------------------------------------------------- Timers --------------------------------------------------------
	// Registers a timer, or returns the existing one with the same group, name and type. Thread safe.
	TimerId RegisterTimer(const char* pGroup, const char* pName, uint32 color = 0, TimerType type = TimerType::CPU);
	// Names the calling thread in the profiler and in the OS (debuggers, PIX).
	void SetThreadName(const char* pName);

	// -------------------------------------------------------- Stats --------------------------------------------------------
	void ResetStats();					// All timers.
	void ResetStats(TimerId timer);
	void ResetGroup(const char* pGroup);
	void SetStatsWindow(uint32 frames);

	// -------------------------------------------------------- Overlay --------------------------------------------------------
	bool IsOverlayOpen();
	// True while the fullscreen overlay owns the input. Code that reads keys through ImGui outside of window focus
	// checks should test this.
	bool IsCapturingInput();
	void SetFrozen(bool frozen);
	bool IsFrozen();

	// -------------------------------------------------------- Capture --------------------------------------------------------
	// Saves the last 'frameCount' frames (0 = all in memory) to Temp/Profiles. Returns the file path, or "" on failure.
	std::string SaveLastFrames(uint32 frameCount = 0);
	// Records the next 'frameCount' frames to a new file. 0 = until StopRecording.
	bool StartRecording(uint32 frameCount = 0);
	void StopRecording();
	bool IsRecording();
	// Opens a .rsprof file in the overlay.
	bool LoadCapture(const std::string& path);

	// -------------------------------------------------------- Counters --------------------------------------------------------
	CounterId RegisterCounter(const char* pName, CounterUnit unit = CounterUnit::Count, bool resetEveryFrame = false);
	void CounterSet(CounterId counter, double value);
	void CounterAdd(CounterId counter, double value);

	// ---------------------------------------------------- Implementation ----------------------------------------------------
	namespace Internal
	{
#pragma warning(push)
#pragma warning(disable : 4324) // Padded on purpose: the two positions are on their own cache lines.
		// Lock free single producer (the owning thread) single consumer (EndFrame) ring of events.
		struct ThreadLog
		{
			uint64* pEvents = nullptr;
			uint32 capacity = 0;
			uint32 mask = 0;
			ThreadId threadId = 0;
			alignas(64) std::atomic<uint32> writePos = 0;	// Written by the owning thread.
			alignas(64) std::atomic<uint32> readPos = 0;	// Written by EndFrame.
			std::atomic<uint32> dropped = 0;				// Events lost because the ring was full.
			std::atomic<bool> retired = false;				// The thread has exited.

			ThreadLog(uint32 capacityPow2, ThreadId id);
			~ThreadLog();

			inline void Push(uint64 event)
			{
				const uint32 w = writePos.load(std::memory_order_relaxed);
				const uint32 r = readPos.load(std::memory_order_acquire);
				if (w - r >= capacity)
				{
					dropped.fetch_add(1, std::memory_order_relaxed);
					return; // Never block the game.
				}
				pEvents[w & mask] = event;
				writePos.store(w + 1, std::memory_order_release);
			}
		};
#pragma warning(pop)

		extern std::atomic<bool> g_Collecting;
		extern std::atomic<uint32> g_Generation;	// Changes on Init/Release, so threads create new logs.
		extern thread_local ThreadLog* t_pThreadLog;
		extern thread_local uint32 t_Generation;
		ThreadLog* CreateThreadLog();

		inline void PushEvent(EventType type, TimerId timer)
		{
			if (!g_Collecting.load(std::memory_order_relaxed))
				return;
			ThreadLog* pLog = t_pThreadLog;
			if (pLog == nullptr || t_Generation != g_Generation.load(std::memory_order_relaxed))
			{
				pLog = CreateThreadLog();
				if (!pLog)
					return;
			}
			pLog->Push(Event::Pack(type, timer, GetTicks()));
		}

		// GPU scopes. Return/take a token; ~0u means "not timed".
		uint32 GpuBeginScope(RHI::CommandContext& context, TimerId timer);
		void GpuEndScope(RHI::CommandContext& context, uint32 token);
		void GpuBeginEvent(RHI::CommandContext& context, const char* pName);
		void GpuEndEvent(RHI::CommandContext& context);
	}

	inline void EnterScope(TimerId timer) { Internal::PushEvent(EventType::Enter, timer); }
	inline void LeaveScope(TimerId timer) { Internal::PushEvent(EventType::Leave, timer); }

	class ScopeGuard
	{
	public:
		explicit ScopeGuard(TimerId timer) : m_Timer(timer) { EnterScope(timer); }
		~ScopeGuard() { LeaveScope(m_Timer); }
		ScopeGuard(const ScopeGuard&) = delete;
		ScopeGuard& operator=(const ScopeGuard&) = delete;
	private:
		TimerId m_Timer;
	};

	class GpuScopeGuard
	{
	public:
		GpuScopeGuard(RHI::CommandContext& context, TimerId timer, const char* pName) : m_Context(context)
		{
			Internal::GpuBeginEvent(context, pName);
			m_Token = Internal::GpuBeginScope(context, timer);
		}
		~GpuScopeGuard()
		{
			Internal::GpuEndScope(m_Context, m_Token);
			Internal::GpuEndEvent(m_Context);
		}
		GpuScopeGuard(const GpuScopeGuard&) = delete;
		GpuScopeGuard& operator=(const GpuScopeGuard&) = delete;
	private:
		RHI::CommandContext& m_Context;
		uint32 m_Token = ~0u;
	};
}

// The function local static registers the timer once (thread safe). After that a scope is two event writes.
#define RS_PROFILE_SCOPE_G(group, name, color) \
	static const ::RS::Profiler::TimerId RS_PROFILER_UNIQUE(_rsProfTimer) = ::RS::Profiler::RegisterTimer(group, name, color, ::RS::Profiler::TimerType::CPU); \
	::RS::Profiler::ScopeGuard RS_PROFILER_UNIQUE(_rsProfScope)(RS_PROFILER_UNIQUE(_rsProfTimer))
#define RS_PROFILE_SCOPE(name) RS_PROFILE_SCOPE_G("Default", name, 0)
#define RS_PROFILE_FUNCTION() RS_PROFILE_SCOPE_G("Default", __FUNCTION__, 0)

#define RS_PROFILE_DEFINE(var, group, name, color) \
	static const ::RS::Profiler::TimerId var = ::RS::Profiler::RegisterTimer(group, name, color, ::RS::Profiler::TimerType::CPU)
#define RS_PROFILE_SCOPE_VAR(var) ::RS::Profiler::ScopeGuard RS_PROFILER_UNIQUE(_rsProfScope)(var)

#define RS_PROFILE_THREAD(name) ::RS::Profiler::SetThreadName(name)

// Frame hooks, called by EngineLoop. An application with its own loop calls them in this order.
#define RS_PROFILE_BEGIN_FRAME() ::RS::Profiler::BeginFrame()
#define RS_PROFILE_UPDATE() ::RS::Profiler::Update()
#define RS_PROFILE_END_FRAME() ::RS::Profiler::EndFrame()

#define RS_PROFILE_GPU_SCOPE_G(context, group, name, color) \
	static const ::RS::Profiler::TimerId RS_PROFILER_UNIQUE(_rsProfGpuTimer) = ::RS::Profiler::RegisterTimer(group, name, color, ::RS::Profiler::TimerType::GPU); \
	::RS::Profiler::GpuScopeGuard RS_PROFILER_UNIQUE(_rsProfGpuScope)(context, RS_PROFILER_UNIQUE(_rsProfGpuTimer), name)
#define RS_PROFILE_GPU_SCOPE(context, name) RS_PROFILE_GPU_SCOPE_G(context, "GPU", name, 0)

#define RS_PROFILE_COUNTER_SET(name, value) \
	do { static const ::RS::Profiler::CounterId _rsProfCounter = ::RS::Profiler::RegisterCounter(name); ::RS::Profiler::CounterSet(_rsProfCounter, (double)(value)); } while (0)
#define RS_PROFILE_COUNTER_ADD(name, value) \
	do { static const ::RS::Profiler::CounterId _rsProfCounter = ::RS::Profiler::RegisterCounter(name); ::RS::Profiler::CounterAdd(_rsProfCounter, (double)(value)); } while (0)
#define RS_PROFILE_FRAME_COUNTER_ADD(name, value) \
	do { static const ::RS::Profiler::CounterId _rsProfCounter = ::RS::Profiler::RegisterCounter(name, ::RS::Profiler::CounterUnit::Count, true); ::RS::Profiler::CounterAdd(_rsProfCounter, (double)(value)); } while (0)

#else // RS_PROFILER_ENABLED

#define RS_PROFILE_SCOPE_G(group, name, color)
#define RS_PROFILE_SCOPE(name)
#define RS_PROFILE_FUNCTION()
#define RS_PROFILE_DEFINE(var, group, name, color)
#define RS_PROFILE_SCOPE_VAR(var)
#define RS_PROFILE_THREAD(name)
#define RS_PROFILE_BEGIN_FRAME()
#define RS_PROFILE_UPDATE()
#define RS_PROFILE_END_FRAME()
// GPU scopes keep their debugger markers.
#define RS_PROFILE_GPU_SCOPE_G(context, group, name, color) RS_RHI_SCOPED_EVENT(context, name)
#define RS_PROFILE_GPU_SCOPE(context, name) RS_RHI_SCOPED_EVENT(context, name)
#define RS_PROFILE_COUNTER_SET(name, value)
#define RS_PROFILE_COUNTER_ADD(name, value)
#define RS_PROFILE_FRAME_COUNTER_ADD(name, value)

#endif // RS_PROFILER_ENABLED
