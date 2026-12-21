# RS Profiler

An engine-owned CPU, GPU and memory profiler with a MicroProfile-style overlay. It is compiled into Debug and
Release builds (`RS_PROFILER_ENABLED=1`) and compiled out of Production builds (`RS_PROFILER_ENABLED=0`), where every
macro below expands to nothing (GPU scopes keep their PIX/RenderDoc markers).

The code lives in `Projects/Engine/Src/Profiler/`. The design is in [ProfilerPlan.md](ProfilerPlan.md).

## Quick start

`EngineLoop` initializes the profiler after the graphics device and calls the frame hooks, so every application gets
it for free. The overlay is drawn with ImGui, so the application must call `ImGuiRenderer::Init` and
`ImGuiRenderer::Render` (Game1, the Editor and the Sandbox do).

| Key | Action |
| --- | --- |
| PAUSE | Open or close the fullscreen overlay. While it is open it owns all input: the game sees no keys, buttons, wheel or mouse movement. |
| Shift+PAUSE | Compact HUD in the top right corner (FPS, CPU and GPU ms, a small frame graph). It takes no input. |
| ESC | Close an open menu or popup, else close the overlay. ESC never quits the application while the overlay is open. |
| Space | Freeze the view (the profiler keeps recording in the background). |
| Ctrl+R | Reset all statistics. |
| Ctrl+F | Search timers (switches to the Timers view). |
| F | Frame the selected frames in the timeline (or the newest frame). |
| § | Open or close the console over the overlay. While it is open it has the keyboard: only PAUSE and Shift+PAUSE still control the overlay. |

## Instrumenting code

```cpp
#include "Profiler/Profiler.h"

void Physics::Step()
{
    RS_PROFILE_FUNCTION();                          // Group "Default", name = function name.
    {
        RS_PROFILE_SCOPE_G("Physics", "Broadphase", 0);   // Group, name, color (0xRRGGBB, 0 = from the name).
        ...
    }
}

void Renderer::DrawShadows(RHI::CommandContext& context)
{
    RS_PROFILE_GPU_SCOPE_G(context, "Render", "Shadows", 0);   // GPU timestamps and a PIX/RenderDoc marker.
    ...
}
```

| Macro | Use |
| --- | --- |
| `RS_PROFILE_SCOPE(name)` / `RS_PROFILE_SCOPE_G(group, name, color)` | CPU scope until the end of the block. Names must be string literals (or live for the whole process). |
| `RS_PROFILE_FUNCTION()` | CPU scope named after the function. |
| `RS_PROFILE_DEFINE(var, group, name, color)` + `RS_PROFILE_SCOPE_VAR(var)` | Register once, use the timer in several places. |
| `RS_PROFILE_GPU_SCOPE(context, name)` / `RS_PROFILE_GPU_SCOPE_G(context, group, name, color)` | GPU scope on a command context. Must end before the context is finished. |
| `RS_PROFILE_THREAD(name)` | Names the calling thread in the timeline. |
| `RS_PROFILE_COUNTER_SET(name, value)` / `RS_PROFILE_COUNTER_ADD(name, value)` | A counter that keeps its value between frames. |
| `RS_PROFILE_FRAME_COUNTER_ADD(name, value)` | A counter that is reset every frame (draw calls, allocations). |
| `RS_PROFILE_BEGIN_FRAME()` / `RS_PROFILE_UPDATE()` / `RS_PROFILE_END_FRAME()` | Frame hooks, already called by `EngineLoop`. |

A CPU scope costs two 8-byte writes into a lock-free per-thread ring. Run `UnitTests.exe "[benchmark]"` to print the
cost on your machine.

Counters can also be registered with a unit: `Profiler::RegisterCounter("Memory/Pool", CounterUnit::Bytes)` and
`Profiler::CounterSet(id, value)`.

## Built in data

* Timers `Frame/CPU` (frame start to frame end on the main thread) and `Frame/GPU` (first to last GPU timestamp of the
  frame on the graphics queue).
* Engine scopes: `Engine/PollEvents`, `Input`, `FixedTick`, `Device BeginFrame`, `Tick`, `Audio`, `Render/Present`,
  `Render/ImGui Record`, `Render/Shader Hot Reload`, `Assets/Load FBX`, `Assets/Load Image`, GPU `ImGui` and `Text`,
  plus the passes of Game1, the Sandbox and the Editor. The overlay measures itself under the `Profiler` group.
* Threads: Main, the FileWatcher and the Sound threads, and every thread that calls `RS_PROFILE_THREAD`.
* Counters: process working set and private bytes, process CPU %, VRAM local/non-local usage and budget, RHI buffer,
  texture and other object counts and bytes, and the memory of the profiler's own frame history.

## Views

* **Frame graph** (always on top): CPU (left half of each bar) and GPU (right half) time per frame, colored against the
  reference (green below, yellow up to 2x, red above). Hover for numbers, click or drag to select frames, right click to
  clear the selection, wheel to scroll back in history.
* **Detailed**: a timeline with one row per thread and GPU queue. Wheel zooms, dragging pans, Shift+wheel scrolls the
  rows, double click zooms to a scope, click highlights all calls of a timer, right click opens the timer menu. Thread
  headers collapse on click; right click a header to move or hide the thread.
  While **Follow** is on, the view tracks the newest frame; zooming and panning keep following and keep the range
  relative to the newest frame ("Fit frame" resets it). Selecting frames in the frame graph, F or a double click stop
  following; a "Not following" label shows it, and "Follow newest" or a right click on the frame graph resumes. If the
  viewed frames leave the history, the view follows the newest frame again.
* **Timers**: all timers grouped by group, with Last, Avg, Min, Max, EMA, Excl Avg, Excl Max, Calls/frame, Call
  min/max, % of frame and a sparkline. Click a header to sort, Ctrl+F to search. "Stats of the selection" computes the
  table from the selected frames only. Right click a row to reset it, pin it to the Graphs view, highlight it in the
  timeline, copy its stats, set a "red above" threshold, average only the frames where it ran, or change its color.
* **Graphs**: frame time (or FPS), pinned timers and pinned counters over time, with optional average and EMA lines.
* **Counters**: every counter with its current, min, max and average value and a sparkline, plus VRAM bars against the
  OS budget (red above 90%).

### Statistics

| Stat | Definition |
| --- | --- |
| Last | Total of the most recent frame. |
| Avg | Mean frame total over the window (default 120 frames, Options > Stats window). |
| Min / Max | Over the window. |
| EMA | `ema += alpha * (x - ema)`, alpha 0.05 by default (Options > EMA alpha). |
| Calls/frame | Average over the window, max in parentheses. |
| Call min/max | Shortest and longest single call since the last reset. |
| Excl Avg / Max | The same for exclusive time (time not spent in child scopes). |
| % frame | Avg divided by the Avg of `Frame/CPU` (or `Frame/GPU` for GPU timers). |

Frames in which a timer did not run count as 0, unless "Average only frames where it ran" is set for that timer.

## Captures

The Capture menu (and the console) can

* **Record** until stopped, or **capture the next N frames**, streaming to disk on the `ProfilerWriter` thread;
* **Save the last N frames** of the history (0 = all of it);
* **Load** a capture into the overlay (the status line shows "Viewing ..."; Capture > Close file returns to live data);
* **Export a Chrome trace** (`.json`) of the selection or the whole view, for https://ui.perfetto.dev or
  `chrome://tracing`.

Files are written to `Temp/Profiles/<app>_<date>_<time>.rsprof`. Start an application with `-profile <file>` to open a
capture at startup. `-stablePowerState` asks the driver for stable GPU clocks (needs Windows developer mode).

### Console commands

The console suggests the arguments (views, groups, timers, captures) while a command is typed. Pick one with the arrow keys
and Enter, or complete it with Tab. Other commands can add theirs with `Console::SetArgSuggestions`.

| Command | Effect |
| --- | --- |
| `profiler.ui [full\|hud\|close]` | Open or close the overlay. Without an argument it toggles the fullscreen overlay, like PAUSE. |
| `profiler.reset [group or timer]` | Reset all statistics, one group, or one timer (`Name` or `Group/Name`). |
| `profiler.window <frames>` | Set the statistics window. |
| `profiler.freeze` | Toggle the frozen view. |
| `profiler.capture [frames]` | Record the next N frames (300 if left out). |
| `profiler.save [frames]` | Save the last N frames of history. |
| `profiler.load <path>` | Open a capture in the overlay. |
| `profiler.group <name> on\|off` | Show or hide a group in the overlay. |
| `profiler.stats [filter]` | Print the per timer statistics to the console and the log. |

### AI agents

Agents can drive the profiler through the `engine-mcp` MCP server: read frame times and timer stats, inspect the slowest
frame, measure the next N frames, record and load captures. See [EngineMCP.md](EngineMCP.md).

## Settings

The overlay settings are saved in the engine Config under `Profiler/...` (opacity, reference, FPS axis, vivid colors,
view mode, pinned timers and counters, hidden groups, thread order, hidden threads, thresholds, statistics window, EMA
alpha and history length).

## The .rsprof format (version 1)

All integers are little endian. `varint` is unsigned LEB128, `svarint` is zigzag encoded LEB128, strings are a varint
length followed by UTF-8 bytes.

```
Header (32 bytes):  "RSPF"  u32 version  u64 ticksPerSecond  u64 startTicks  u64 reserved
Chunks:             u32 tag  u32 payloadSize  payload
```

| Chunk | Payload |
| --- | --- |
| `META` | Timers (name, group, u32 color, u8 type), thread names, counters (name, u8 unit, u8 resetEveryFrame), frame CPU timer, frame GPU timer. Written first and again whenever a table grows; later frames use the latest META. |
| `FRAM` | varint frameIndex, varint cpuBegin, varint duration; per thread: varint thread, varint droppedEvents, scopes; u8 gpuValid and, if set, svarint gpuBegin - cpuBegin, varint gpu duration, varint overflow, varint queue count and scopes per queue; varint counter count, varint changed count and (varint index, f64 value) per changed counter. |
| `FOOT` | varint frame count and (varint frameIndex, u64 file offset) per frame. |

Scopes are a varint count followed by `varint timer, varint depth, svarint start delta (to the previous scope or to the
frame/GPU begin), varint duration, varint exclusive`. All times are CPU ticks; GPU timestamps are converted with the
clock calibration before they are stored. Readers skip unknown chunks, and a file that ends early (a crash during a
recording) loads up to its last complete chunk.

## Implementation notes

* Each thread has its own single-producer ring of 8-byte events (2 bits type, 14 bits timer, 48 bits ticks). `EndFrame`
  drains all rings on the main thread, pairs Enter/Leave events into scope records and stores them in the frame in which
  they end. Events of a full ring are dropped and counted (shown in the status line).
* GPU timing uses one timestamp query heap and readback buffer per queue and frame in flight (4096 queries by default).
  Results arrive a few frames later and are added to the frame they belong to. Nesting is rebuilt from containment.
  Scopes beyond the query capacity are counted as overflow.
* The frame history keeps 1024 frames or 64 MB, whichever is reached first; the oldest frames are evicted.
* The overlay reads frames through `IProfilerDataSource`, implemented by the live ring, a frozen snapshot and a loaded
  file.
