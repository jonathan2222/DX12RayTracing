# RS Profiler — Implementation Plan

An engine-owned CPU, GPU and memory profiler. The overlay looks and behaves like MicroProfile, with some fine-tuning, and opens with the **PAUSE** key over the running viewport.

## Goals

- Profile any thread and any scope or function on the CPU, and any pass on the GPU (graphics and compute queues).
- Keep **statistics for every timer (tag)**, not just the whole frame: last, average, min, max, a running average (EMA), calls per frame and exclusive time. You can reset one timer, a group or everything.
- Show frame time in ms and FPS over time, with target lines.
- Track memory: process RAM, VRAM usage against the budget, and RHI allocations, plus custom counters.
- Record to a compact **binary file** (`.rsprof`) and load it back into the same overlay.
- Keep overhead low: one scope costs about 2×8 bytes and ~20–40 ns. The whole profiler compiles out in `Production`.
- Make it easy to extend: data collection, stats, storage and UI are separate layers.

## What the engine already provides

| Need | Existing piece |
|---|---|
| GPU timestamps | `RHI::QueryHeap`, `CommandContext::WriteTimestamp`, `ResolveQueries`, `Device::GetTimestampFrequency` |
| GPU debugger markers | `CommandContext::BeginEvent/EndEvent`, `RS_RHI_SCOPED_EVENT` |
| UI | Dear ImGui 1.89.7 (docking branch) via `ImGuiRenderer::Draw/Render` |
| Toggle key | `RS::Key::PAUSE` (Key.h:89); keys can bypass ImGui via `Input::AlwaysListenToKey`, the same way as the console |
| Frame loop | `EngineLoop::Run` (`FrameTimer`, `Device::BeginFrame`, `Tick`) |
| Thread naming | `Utils/Misc/ThreadUtils.h` |
| Tests | `Projects/UnitTests` (Catch2) |
| Build | Premake picks up every file under `Engine/Src/` automatically |

## Architecture

```
Projects/Engine/Src/Profiler/
  Profiler.h               Public API and macros (the only header gameplay code includes)
  ProfilerTypes.h          TimerId, Event packing, ThreadId, constants
  ProfilerTimers.h/.cpp    Timer registry: name, group, color, type (CPU/GPU)
  ProfilerCPU.h/.cpp       Per-thread event logs, frame boundaries
  ProfilerGPU.h/.cpp       Query heaps, resolve, readback, CPU/GPU clock alignment
  ProfilerCounters.h/.cpp  Memory and custom counters
  ProfilerFrames.h/.cpp    Ring of completed frames (CPU + GPU + counters); the data source for the UI
  ProfilerStats.h/.cpp     Per-timer and per-frame statistics
  ProfilerCapture.h/.cpp   .rsprof writer (background thread) and reader; Chrome trace export
  ProfilerOverlay.h/.cpp   ImGui overlay (MicroProfile-style views)
  ProfilerDraw.h/.cpp      ImDrawList helpers: bars, timeline, graphs, tooltips
```

Data flows one way:

```
macros ──> per-thread logs ─┐
GPU scopes ─> query heaps ──┼─> Profiler::EndFrame ─> Frame ring ─> Stats ─> Overlay
counters ───────────────────┘                         │
                                                      └─> Capture writer (.rsprof)
```

The overlay reads only from the **frame ring** through a small `IProfilerDataSource` interface. A loaded `.rsprof` file implements the same interface, so the same UI works for live and recorded data.

### Compile switch

- Add `RS_PROFILER_ENABLED=1` in premake for `Debug` and `Release`, and `0` for `Production`.
- When it is 0, every macro expands to nothing and the `Profiler/` .cpp files compile to empty stubs.

## Public API (Profiler.h)

```cpp
// CPU
RS_PROFILE_FUNCTION();                          // Timer named after __FUNCTION__, group "Default"
RS_PROFILE_SCOPE("Name");                       // Group "Default"
RS_PROFILE_SCOPE_G("Group", "Name", 0xRRGGBB);  // Explicit group and color (MicroProfile-style)
RS_PROFILE_DEFINE(var, "Group", "Name", color); // Declare once, then RS_PROFILE_SCOPE_VAR(var) in hot code
RS_PROFILE_THREAD("Audio");                     // Name the current thread (also calls SetThreadDescription)

// GPU (also emits BeginEvent/EndEvent, so RenderDoc and PIX keep their markers)
RS_PROFILE_GPU_SCOPE(context, "Draw GBuffer");
RS_PROFILE_GPU_SCOPE_G(context, "Group", "Name", color);

// Counters
RS_PROFILE_COUNTER_SET("Render/DrawCalls", value);
RS_PROFILE_COUNTER_ADD("Render/DrawCalls", 1);

// Engine-side hooks (called by EngineLoop only)
Profiler::Init(const ProfilerDesc&); Profiler::Release();
Profiler::BeginFrame(); Profiler::EndFrame();
```

- **Timer registration:** each macro creates a function-local `static TimerId` that registers itself once, thread-safe via a magic static. After that, every call is one index lookup. The ID is a `uint16` index into the timer table (up to 16k timers).
- **Color:** if no color is given, it is derived from a hash of the name, so it stays stable between runs.

## Phase 0 — Prerequisites (RHI and engine plumbing)

1. **Clock calibration:** add `Device::GetClockCalibration(QueueType, uint64& gpuTicks, uint64& cpuTicks)`. In DX12 this is `ID3D12CommandQueue::GetClockCalibration`, with CPU ticks from QPC.
2. **Memory info:** add `Device::GetMemoryInfo()`, returning local and non-local usage and budget from `IDXGIAdapter3::QueryVideoMemoryInfo`.
3. **RHI allocation counters:** count objects and bytes per resource kind (buffers, textures, other) in `CreateBuffer/CreateTexture` and in the destroy/pending-removal path. They feed the counters view.
4. **Readback check:** confirm that a readback `Buffer` can be mapped persistently. If not, add `Map/Unmap` for `MemoryType::Readback`.
5. **Compute queue:** confirm `WriteTimestamp` and `ResolveQueries` work on the compute queue. Copy-queue timestamps are optional and need `CopyQueueTimestampQueriesSupported`, so skip them for now.
6. **Premake:** add the `RS_PROFILER_ENABLED` define.
7. **ImGui in every app:** Sandbox doesn't initialise or render ImGui yet. Add `ImGuiRenderer::Init/Render` there, or let `EngineLoop` own the ImGui init when the profiler is enabled.
8. **Input:** call `Input::AlwaysListenToKey(Key::PAUSE)`. Check that GLFW reports the Pause key as `Key::PAUSE`.
   - Note: **Ctrl+Pause sends `VK_CANCEL`**, so don't bind anything to Ctrl+Pause.
9. **Exclusive input capture** in `Input`. This is the base for the overlay's input rules; see [Input ownership](#input-ownership-fullscreen-overlay-only) below.

## Phase 1 — CPU core and per-timer statistics

**Event format (8 bytes, the same idea as MicroProfile):**

```
bits 63..62  type   (Enter, Leave, Meta)
bits 61..48  TimerId (14 bits)
bits 47..0   QPC ticks (48 bits is ~3 days at 10 MHz; the frame stores a 64-bit base)
```

**Per-thread log:**
- A `thread_local ThreadLog*` is created on a thread's first event and registered in a global list under a mutex. This happens once per thread.
- Each log is a ring of fixed-size chunks (for example 64 KB). The writer only writes; publishing happens with one `std::atomic<uint32>` write position (release store).
- If a thread overflows its ring within one frame, it drops events, counts the drop and shows a warning in the overlay. It never blocks.
- When a thread exits, its log is marked retired. The log is freed once its last frame leaves the ring.

**Frames:**
- `Profiler::BeginFrame` is called at the top of the `EngineLoop::Run` iteration and `EndFrame` after `Tick`.
- `EndFrame` records each thread's write position (acquire load) and the QPC time, then closes `FrameRecord N`.
- A `FrameRecord` holds a CPU start and end, per-thread `[begin, end)` ranges into the logs, the GPU results (filled in later), and counter samples.
- The ring holds `ProfilerDesc::frameHistory` frames (default 1024). It is limited by a memory budget (default 64 MB) and evicts the oldest frame first.
- A scope that spans a frame boundary:
  - On the timeline, it is drawn across the boundary.
  - In the stats, it counts towards the frame in which it **ends**.

**Statistics (ProfilerStats):**
- Run once per completed frame, on the main thread inside `EndFrame`. This walks only the new frame's events.
- Per thread, an enter/leave stack gives each scope instance its **inclusive** and **exclusive** time.
- Per timer, per frame:
  - `frameTotal` (sum of all calls)
  - `frameExclusive`
  - `callCount`
  - `callMin` / `callMax` (single-call extremes)
- Per timer, accumulated:

| Stat | Definition |
|---|---|
| Last | `frameTotal` of the most recent frame |
| Avg | Mean of `frameTotal` over the **window** (default 120 frames; configurable). Uses a per-timer ring of the last W values, so min and max also fall correctly when old peaks leave the window. |
| Min / Max (window) | Over the same window. The ring is rescanned only when the evicted value was the current min or max. |
| Min / Max (since reset) | All-time extremes since the last reset |
| EMA | `ema = ema + α·(x − ema)`, with α set in the options (default 0.05) |
| Calls/frame | Average over the window, plus the max |
| Per-call min/max | Shortest and longest single call since reset |
| Excl Avg / Excl Max | The same as above for exclusive time |
| % of frame | `avg / avgFrameTime` |

- Frames where a timer doesn't run count as 0 by default. A per-timer option averages only the frames where it ran, which is useful for intermittent work.
- **Reset:** `Profiler::ResetStats()`, `ResetStats(TimerId)` or `ResetGroup(name)`. These clear the window and since-reset values. Raw frame history is kept.
- Frame-level stats (CPU ms, GPU ms, FPS) are handled as built-in timers `Frame/CPU` and `Frame/GPU`, so they use the same code path.
- `FrameStats` and `FrameTimer` keep working. Later, `FrameStats.frame.*` can read from the profiler instead of computing its own values.

**Console commands** (in `EngineLoop::InitConsoleCommands`):
- `profiler.reset [timer|group]`
- `profiler.window <frames>`
- `profiler.freeze`
- `profiler.capture <frames>`
- `profiler.group <name> on|off`

**Tests (UnitTests):**
- Event packing round trip.
- Nested scope inclusive and exclusive time on a hand-built log.
- Window avg/min/max with eviction, including the eviction of a current max.
- EMA.
- Reset.
- 8 threads × 100k scopes stress test with no lost events below the budget.
- An overhead benchmark (ns per scope) whose result is printed.

## Phase 2 — Overlay v1 (MicroProfile-style shell, frame graph, timers table)

**Toggle and layering:**
- `PAUSE` toggles the overlay. `Shift+PAUSE` cycles a compact HUD mode, which shows FPS, ms and a small frame graph in a corner.
- The overlay is a full-viewport ImGui window with `NoBackground | NoDecoration | NoSavedSettings`.
  - Its panels use a configurable background alpha (default 0.75), so the game stays visible underneath.
  - The viewport keeps rendering. Nothing is replaced.
- It is queued with `ImGuiRenderer::Draw` from `EngineLoop` before `Tick`, so it is drawn when the app calls `ImGuiRenderer::Render`. In the Editor it covers the whole editor window.
- While the **fullscreen overlay** is open, it owns all input: keyboard, mouse buttons, wheel and mouse movement. The game, Sandbox, Editor and the engine's own hotkeys get nothing until it closes. The HUD mode does **not** capture input. See [Input ownership](#input-ownership-fullscreen-overlay-only).

**Layout (top to bottom, MicroProfile-like):**

1. **Menu bar:**
   - Mode: Detailed / Timers / Graphs / Counters
   - Groups (checkbox per group)
   - Reference (16.6 / 33.3 / custom ms)
   - Options: opacity, window size, EMA α, history length, colors
   - Capture: record, capture N frames, save last N, load file
   - Reset
   - **Freeze**
2. **Frame history bar graph:**
   - One bar per frame for CPU (and GPU, side by side or stacked), colored green/yellow/red against the reference.
   - Hover shows that frame's numbers. Click selects a frame, and dragging selects a range for the other views.
   - Reference lines at 16.6 and 33.3 ms. Toggle between ms and FPS.
3. **Main view**, depending on the mode.

**Timers view (per-tag stats, delivered in this phase):**
- A tree table: Group, then timers. GPU timers appear under their own groups with a GPU icon.
- Columns: Name, Last, Avg, Min, Max, EMA, Excl Avg, Excl Max, Calls/frame, Call min/max, % frame, and an inline sparkline of the window.
- Sort by any column. Search box. "Show only active" filter.
- Row context menu: Reset, Pin to graph, Highlight in timeline, Copy stats.
- Group rows show the sum over their children.
- Values above the reference turn red; the threshold can be set per timer.

**Freeze:** collection keeps running internally, but the UI shows a snapshot of the ring so you can inspect a spike. The capture writer isn't affected.

### Input ownership (fullscreen overlay only)

**Rule:** when the fullscreen overlay is open, every input goes to the profiler, and the project or Editor underneath sees **no** input. This is true even where the overlay is see-through and no panel is under the mouse. When the overlay is closed, or in HUD mode (Shift+PAUSE), input works exactly as it does today.

**Why today's code isn't enough:**
- `Input::KeyCallback`, `MouseButtonCallback` and `MouseScrollCallback` drop events only while ImGui wants them (`ImGuiRenderer::WantKeyInput`). Over the see-through parts of the overlay, ImGui doesn't want them, so they would reach the game.
- `CursorPositionCallback` is never filtered. A game camera driven by `GetMouseDelta` would still turn.
- Engine hotkeys in `EngineLoop` (ESC quits, F11, the console key), `RenderDoc` (F10) and `DebugWindowsManager` shortcuts all read `Input` directly.
- The Editor is itself ImGui. Its docked windows would still get hover, clicks and keyboard focus.
- A game may have locked the mouse (`LockMouse`, cursor disabled and ImGui input off). The overlay would then be unusable.

**Engine side: an exclusive capture in `Input`**

This is the first step of the input-layer system the TODO at the top of `Input.cpp` asks for. It should be kept small, but shaped so it can grow into full layers later.

```cpp
// Input.h
void BeginExclusiveCapture(const char* owner);   // e.g. "Profiler"
void EndExclusiveCapture(const char* owner);
bool IsExclusivelyCaptured() const;
void AllowDuringCapture(const Key& key);         // keys that still reach Input, e.g. PAUSE
```

While a capture is active:

| Input | Behavior for the project/Editor |
|---|---|
| Keys | `KeyCallback` doesn't update `s_KeyMap`, except for keys passed to `AllowDuringCapture` (only `PAUSE`, so the overlay can be closed again). The existing always-listen list (such as the console key) is **not** let through during a capture. |
| Mouse buttons, wheel | Not updated. |
| Mouse position | `GetMousePos` returns the value it had when the capture began, and `GetMouseDelta` returns zero. The real position keeps being tracked internally, so nothing jumps when the capture ends. |
| Keys/buttons held when the capture begins | Released for the game: they get `FIRST_RELEASED` and then `RELEASED`, so nothing gets stuck (for example W walking forever). On `EndExclusiveCapture`, every key starts as released. A key that is still physically held only becomes pressed again on its next press, so there are no phantom clicks. |
| Mouse lock | `BeginExclusiveCapture` remembers whether the mouse was locked, unlocks it (shows the cursor, enables ImGui input), and `EndExclusiveCapture` restores the lock. |
| ImGui (`ImGuiAdapter`) | Keeps receiving all GLFW events, so the overlay itself works. |

- The GLFW callbacks always forward to `ImGuiAdapter` first, as now. The capture check sits only in front of the engine's own `s_KeyMap`/`s_MBMap`/mouse-state updates.
- The PAUSE toggle is read by the profiler through the allowed-key path, so it works whether or not the overlay is open.

**ImGui side: blocking the Editor's and the game's ImGui windows**

- The overlay is drawn as a full-viewport ImGui **modal popup**. It uses `BeginPopupModal` with no title bar or background, and with `ImGuiCol_ModalWindowDimBg` set to alpha 0, so nothing dims.
  - ImGui then blocks hover, clicks, scrolling and keyboard focus for every window behind the modal. This covers the Editor's docked windows, `DebugWindowsManager`, the Console and toast notifications.
  - Menus, tooltips and child windows inside the overlay still work, because they are opened from within the modal.
- Opened with the docking flag on (Editor): the modal floats above the dock space and doesn't dock. Multi-viewports are off in the Editor today. If they are turned on later, the modal still blocks the other platform windows, but this has to be checked then.
- **Global ImGui key reads aren't blocked by a modal.** `ImGui::IsKeyPressed` called outside a window's focus checks still sees keys. Today only `Console.cpp:184` does this, and only while the console has focus, which the modal prevents. New code like this should check `Profiler::IsCapturingInput()`, or use ImGui's routed `Shortcut()` API.

**Keys inside the overlay**

| Key | Action |
|---|---|
| PAUSE | Close overlay (releases the capture) |
| Shift+PAUSE | Switch to HUD mode (releases the capture) |
| ESC | Close an open menu or popup; with nothing open, close the overlay. **Never** quits the app while the overlay is open, because the `EngineLoop` ESC check doesn't see the key. |
| Space | Freeze / unfreeze |
| Ctrl+R | Reset stats (all) |
| Ctrl+F | Focus the search box |
| F | Frame the selected frame in the timeline |
| Mouse | Wheel zooms, drag pans, clicks select; on the see-through background too, which does nothing in the game |

**Edge cases to handle**
- The window loses focus while the overlay is open: keep the capture. Releasing keys on focus loss is already Input's job.
- The overlay is toggled in the middle of a frame: the capture starts at the next `Input::PreUpdate`, so the game sees a whole frame either with or without input, never half of one.
- RenderDoc capture (F10) is not available while the overlay is open. That's intended; close the overlay first.
- `-quitAfterFrames` and other automated runs never open the overlay, so they are not affected.

**Tests (UnitTests, no window needed; feed the callbacks directly):**
- During a capture, key, button, wheel and mouse movement leave `IsKeyPressed`, `IsMBPressed`, `GetMouseDelta` and `GetScrollDelta` at their "nothing happened" values.
- PAUSE still arrives during a capture.
- A key held when the capture begins reads as released and doesn't come back as pressed after the capture ends until it is pressed again.
- A locked mouse is unlocked during the capture and locked again afterwards.
- Nested `Begin/EndExclusiveCapture` from a different owner is rejected with a logged warning. There is only one owner for now.

**Drawing:** everything is custom-drawn with `ImDrawList` for speed and to match the MicroProfile look. No ImPlot dependency; it can be added later if needed.

## Phase 3 — GPU timing

- Per queue type (Graphics, Compute), per frame in flight (swap chain buffer count + 1):
  - one `QueryHeap` (Timestamp, default capacity 4096)
  - one readback buffer
- `RS_PROFILE_GPU_SCOPE(ctx, name)`:
  1. `ctx.BeginEvent(name)`.
  2. Atomically allocate 2 query indices from that frame's heap for the context's queue.
  3. `WriteTimestamp(begin)` now, and `WriteTimestamp(end)` plus `EndEvent` in the destructor.
  4. Push `{TimerId, beginIdx, endIdx, queue}` into that frame's GPU scope list (lock-free append; contexts can be recorded on any thread).
  - If the heap is full, it still emits the markers, skips the timing and counts the overflow.
- `Profiler::BeginFrame` writes a "GPU frame begin" timestamp in a tiny context. `EndFrame` writes "GPU frame end", runs `ResolveQueries` for the used range into the frame's readback buffer, `Finish()`es, and stores the fence value.
  - Because `EndFrame` runs after the app's `Present`, the resolve runs after all of the frame's work on that queue.
- **Readback:** each `EndFrame` polls `IsFenceComplete` for older frames. When a frame is complete, it maps the readback buffer, converts GPU ticks to CPU QPC time with the calibration pair, and fills in the `FrameRecord`'s GPU section. The frame's stats are then updated, which is when the GPU timer stats arrive (a few frames late).
- **Nesting** is rebuilt from time containment per queue. This also handles scopes from different contexts.
- **Calibration** is recomputed about once per second to absorb drift. Each GPU frame stores the pair it used.
- **Optional:** a launch argument `-stablePowerState` calls `ID3D12Device::SetStablePowerState(TRUE)` for repeatable timings. This needs Windows Developer Mode.
- **Instrumentation:** wrap the existing passes in Game1, Sandbox and the Editor, the ImGui pass (`ImGuiRenderer::Render`) and `Present`.
- **Tests:** a headless (no window) test on a real device that times a known number of dispatches, checks begin ≤ end, checks containment, and checks that the overflow path doesn't crash.

## Phase 4 — Detailed (timeline) view

- One row per CPU thread (collapsible, ordered and hidable) and one row per GPU queue. Stacked nested bars per depth, in timer colors, with labels clipped to bar width.
- Time ruler with ms ticks, vertical frame boundary lines and frame numbers.
- Mouse wheel zooms around the cursor. Dragging pans. Double-click a bar to zoom to it. `F` frames the selected frame.
- Hover tooltip: name, group, inclusive and exclusive time, depth, plus that timer's **Avg / Min / Max / Calls** from Phase 1.
- Click a bar to highlight every instance of that timer, on all threads and in all frames.
- Bars thinner than 1 px are merged into one "dense" bar per pixel column, which keeps large frames fast.
- GPU bars line up with the CPU timeline thanks to the calibration, so you can see CPU submit → GPU execute latency.

## Phase 5 — Counters, memory and graphs

**Counters sampled per frame:**
- Process working set and private bytes (`GetProcessMemoryInfo`).
- Process CPU % (`GetProcessTimes` delta divided by core count).
- VRAM local and non-local usage against the budget (`Device::GetMemoryInfo`).
- RHI object counts and bytes per kind.
- Custom `RS_PROFILE_COUNTER_*` values.

**Graphs view:**
- Frame ms / FPS over time.
- Any **pinned timers** (Avg and EMA lines optional).
- Any counters.
- Each graph has its own scale and units (ms, MB, %, count), plus min/max/avg labels and a Reset button.

**Counters view:** a table with current, min, max and avg, plus a sparkline. VRAM is shown as a bar against the budget and turns red above 90 %.

## Phase 6 — Capture files (.rsprof)

**File layout (little endian):**

```
Header      magic "RSPF", version, cpuFreq, gpuFreq per queue, calibration, startTime
StringTable timer names, group names, thread names, counter names (indexed)
TimerTable  id, nameIdx, groupIdx, color, type
ThreadTable id, nameIdx
Frame chunk (repeated):
  frameIndex, cpuBegin, cpuEnd
  per thread: eventCount, events delta-encoded ticks as LEB128 varints + timer ids
  per GPU queue: scope list (timerId, begin, end) delta-encoded
  counters: (counterIdx, value) for changed values only
Footer      frame index table (offsets) for fast seeking
```

- Varint delta encoding usually brings events from 8 bytes down to 2–3 bytes. Optional LZ4 per chunk can come later.
- **Writer:** double-buffered on a background thread named `ProfilerWriter`, which is profiled too. Modes:
  - **Record:** continuous until stopped, with a size cap.
  - **Capture next N frames.**
  - **Save last N frames:** dumps the in-memory ring now. This is the most useful mode for "that spike just happened".
- Files are written to `Temp/Profiles/<app>_<date>_<time>.rsprof`.
- **Reader:** implements `IProfilerDataSource`. The overlay's Capture menu has "Load…", which switches the overlay to file mode, freezes it and shows a banner. A launch argument `-profile <file>` loads a file at startup.
- **Export:** Chrome Trace JSON (`.json`), which opens in Perfetto or `chrome://tracing`.
- **Tests:** write → read round trip with identical events, stats and counters; a truncated file loads up to its last complete chunk.

## Phase 7 — Polish and instrumentation

- Settings persisted through `Config`: opacity, pinned timers, enabled groups, reference ms, window size, row order.
- Instrument the engine:
  - `EngineLoop` phases (PollEvents, Input, FixedTick, Tick, Audio, ImGui)
  - `Device::BeginFrame` and pending removals
  - `Present`
  - shader hot reload
  - the FileWatcher and Sound threads (`RS_PROFILE_THREAD`)
  - asset loading
- The overlay measures its own CPU cost and shows it under its own group, so it never hides inside "Frame".
- **Docs:** `Docs/Profiler.md` with usage, macros, keybindings and the file format.
- Later:
  - a lock/wait timer type
  - frame comparison (two selected frames side by side)
  - a stand-alone viewer exe that reuses the overlay
  - a Tracy backend behind the same macros

## Overlay fine-tuning compared with MicroProfile

These are first proposals; change them as you like.

- Docking-aware panels instead of a single fixed-layout canvas. Each view can also open as its own movable window.
- Stats always visible on hover (Avg/Min/Max/EMA) instead of hidden behind a mode switch.
- DPI scaling through `ImGuiRenderer::GetGuiScale`.
- Muted colors with an opacity slider. The game view stays readable underneath.
- Pinned timers shared between the timeline highlight and the graphs.

## Performance budgets

| Item | Target |
|---|---|
| CPU scope (enter+leave) | ≤ 40 ns, 16 bytes |
| GPU scope | 2 timestamps + 2 markers, no CPU stall |
| `EndFrame` (stats for ~5k events) | ≤ 0.2 ms |
| Overlay draw (Detailed view, 5k bars) | ≤ 1.0 ms CPU |
| Memory (default) | ≤ 64 MB ring + ~8 MB stats |

## Order of work and deliverables

| Phase | Result you can see |
|---|---|
| 0 | RHI calibration and memory info, the define, ImGui in all apps, PAUSE wired, exclusive input capture in `Input` (with tests) |
| 1 | Scopes record; `profiler.*` console commands print per-timer stats; unit tests pass |
| 2 | PAUSE opens the overlay and takes all input from the project/Editor: frame bar graph and Timers table with per-tag Avg/Min/Max/EMA and reset |
| 3 | GPU passes appear in the table with their own stats |
| 4 | MicroProfile-style timeline for threads and GPU queues |
| 5 | FPS/ms graphs, pinned timers, memory and VRAM counters |
| 6 | Record/save/load `.rsprof`, Chrome trace export |
| 7 | Settings persistence, full engine instrumentation, docs |

## Open questions

1. Should a frame where a timer doesn't run count as 0 in its average (default), or be skipped?
2. Should the stats window default to frames (120) or seconds (2 s)?
3. Any specific MicroProfile behavior to drop or change, beyond the list above?
4. Should the Editor's own UI work be profiled under its own group by default?
