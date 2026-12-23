# EngineMCP: letting AI agents control the engine

EngineMCP is an [MCP](https://modelcontextprotocol.io) server. With it, Claude Code (or any MCP client) can find, start
and control running engine applications. Right now it covers the [profiler](Profiler.md); other features are added by
registering more engine commands (see [Adding commands](#adding-commands)).

It has two parts:

| Part | Where | What it does |
| --- | --- | --- |
| Remote control | `Projects/Engine/Src/Core/Remote/` | Every Debug and Release application listens on `127.0.0.1`, ports 47600-47615 (the first free one). Commands run on the main thread once per frame, right after the profiler's `EndFrame`. |
| Bridge | `Tools/EngineMCP/` (`EngineMCP.exe`) | Speaks MCP over stdio. It finds applications by probing the ports, starts them, and offers every engine command as an MCP tool. |

## Setup

1. Run `Premake vs2022.bat`, then build **EngineMCP** in **Release** (it is in the *Tools* folder of the solution).
2. `.mcp.json` in the repository root already lists the server as `engine-mcp`. Restart Claude Code, or reconnect with
   `/mcp`.
3. Build the applications you want to control (Debug or Release). The bridge starts the executables from `Build/bin/`.

Claude Code starts and stops `EngineMCP.exe` itself; you never run it by hand. If the exe is rebuilt while Claude Code
is running, reconnect with `/mcp`.

## Tools

The bridge's own tools:

| Tool | Use |
| --- | --- |
| `engine_list_instances` | Running applications: port, app, pid, config, working directory, frame, and which one is connected. |
| `engine_launch` | Starts `Build/bin/<config>-windows-x86_64-x64/<app>/<app>.exe` in its project folder (`Projects/<app>` or `Projects/Games/<app>`; for `<game>Editor`, such as `Game1Editor`, the game's folder; else the repository root), waits until its main loop runs and connects. Arguments: `app`, `config` (`Release` by default), `args`, `waitSeconds`. The application gets `-noErrorDialogs`: after a crash or a failed assert it ends, instead of waiting for a click on a dialog. The end of its log in `Debug/Logs` has the failed assert and its callstack. |
| `engine_connect` | Connects to an application by `port`, `pid` or `app`. Not needed when only one application runs: engine tools then connect by themselves. |
| `engine_commands` | The connected application's commands with their parameter schemas. |
| `engine_call` | Runs any engine command by its engine name (`profiler.stats`) with a `params` object. |

Engine commands (tool name = command name with `_` for `.`):

| Command | What it returns or does |
| --- | --- |
| `engine.info` | App, pid, exe, working directory, config, frame, average FPS, window size and title, vsync, and the open project (`name` and `file`, null without one). |
| `engine.wait_frames` | Answers after N more frames. |
| `engine.quit` | Closes the application normally. The bridge answers when the process has exited. |
| `console.execute` | Runs a command line in the engine console exactly as a user typing it (read or write a variable, call a function with arguments). Answers `ok` and the lines the command printed, each with a level (`info`, `warning`, `error`). |
| `console.list` | The console's commands: name, function or variable, type, value and read only (variables), documentation. Filter by name and kind. |
| `log.tail` | The newest log lines (`[time] [level] [file:line] message`) from the 10000 the application keeps in memory, plus the log file's path. Filter by `level` and text; pass the returned `next` as `since` to follow the log. Leaves out the remote control's own lines about `log.tail` calls. Each run writes its own log file, `Debug/Logs/<Project>_<Computer>_<Config>_<yyyy-mm-dd_HH-MM-SS>.txt` (the start time). Log files older than 2 days are deleted at startup (`Log/MaxAgeDays` in the config, or `-logMaxAgeDays N`; 0 keeps them all). |
| `profiler.status` | Frame counter, history size, frozen, overlay state, recording progress, last CPU/GPU frame time, threads. |
| `profiler.frames` | Frame time summary over the newest N frames: avg/min/p50/p90/p95/p99/max of the CPU and GPU frame time, FPS, hitches and the slowest frames. |
| `profiler.stats` | Per timer avg/min/p50/p95/max/last, exclusive time, calls per frame, longest call, percent of the frame. Filter, type, sort and limit. |
| `profiler.measure` | Waits for the next N frames (and their GPU results), then returns `profiler.frames` and `profiler.stats` for exactly those frames. |
| `profiler.frame` | All scopes of one frame per thread and GPU queue (by index, or `pick`: `newest`, `slowest_cpu`, `slowest_gpu`). |
| `profiler.counters` | Counters (memory, CPU %, VRAM, RHI objects, custom) with current/min/max/avg and unit. |
| `profiler.record_start` / `profiler.record_stop` | Record frames to `.rsprof`. `frames` + `wait` records a fixed number of frames and answers when the file is done. |
| `profiler.save` | Saves the newest N frames of the history; answers when the file is written. |
| `profiler.load` / `profiler.close_file` | Open a capture. The stats commands read it with `source: "view"`. |
| `profiler.export_trace` | Chrome trace (`.json`) of the overlay's view, for https://ui.perfetto.dev. |
| `profiler.overlay` | Shows the overlay (`full`, `hud`, `closed`) and picks its view. `full` takes the game's input. |
| `profiler.freeze`, `profiler.reset`, `profiler.configure`, `profiler.group_visibility` | The same as the overlay's controls. |
| `scene.get_tree` | The open level as trees: layers in draw order, each with its entities nested by parent (ids and names). |
| `scene.component_types` | The components an entity can have, with their fields: type, enum values, kind of asset, list element, range and description. |
| `scene.create_entity` / `scene.destroy_entity` / `scene.duplicate_entity` | Entities. `create_entity` takes `layer` or `parent` and `components` (`{"Sprite": {"Size": [64, 64]}}`). |
| `scene.get_entity` / `scene.find_entity` | An entity's id (saved with the level; undo and Stop keep it), name, layer, parent, children and component field values. `unknownComponents` names components of the level file that this application does not know; they are kept when saving. |
| `scene.set_components` / `scene.remove_component` | Set fields (adding missing components) or remove a component. A reference to an entity is its id or null. Bad input changes nothing. |
| `scene.move_entity` | Reparent, move to a layer, or reorder among siblings. |
| `scene.create_layer` / `scene.update_layer` / `scene.destroy_layer` / `scene.new_level` | Layers (name, visible, locked, draw order) and a fresh level (2D or 3D). |
| `scene.update_level` | The level's name and settings: `dimension` "2D" or "3D" (`LevelSettings`), which the editor canvas follows, `gravity`, and `lighting` (sky and ground color, ambient intensity and exposure). |
| `asset.list` | The asset files of the project and the engine, by kind, and the project's folders (Editor only). |
| `asset.uses` | What names an asset: files, and the entities and fields in them (Editor only). |
| `asset.move` | Renames or moves an asset or a folder, and updates everything that names it (Editor only). |
| `asset.delete` | Moves an asset or a folder to the recycle bin. Answers with what still used it (Editor only). |
| `asset.import` | Copies files or folders into the project (Editor only). |
| `editor.place_asset` | Adds an asset to the open level, as dropping it on the Canvas does (Editor only). |
| `editor.show_asset` | Shows an asset in the Assets window (Editor only). |
| `material.list` | The material files of the application and the engine. |
| `material.get` | A material's fields, and its file. |
| `material.set` | Changes fields of a material, or makes a new one. It is saved, and every mesh that uses it changes at once. |
| `material.reload` | Reads all material files again, after changing them by hand. |
| `physics.state` | How many bodies the playing level has, how many are awake and how many pairs touch. With `entity` also what that one touches and whether it is asleep. |
| `physics.raycast` | What a ray from `origin` in `direction` hits, nearest first, with the point, the normal and the distance. |
| `animation.state` | What entities with an Animator play: per layer the animation, its time, and whether it fades or has ended, and the names of the animations there are. With `joints` also where each joint is. |
| `animation.play` | Plays an animation in a layer of an Animator, with a fade, or stops the layer. While a level is edited it is a preview, which does not change the level; `preview: false` ends it. |
| `audio.state` | The sound output, the volumes, and the sounds that play now with how far they are. |
| `ui.state` | The visible elements of the game's UI: where they are in the picture in pixels, their text, and which button has the focus. Also for a picture of another size. |
| `audio.set_volumes` | Sets `volumes` (Master, Effects, Music, Interface) or `muted` until the application ends. |
| `scene.save_level` / `scene.load_level` / `scene.list_levels` | JSON level files (`Assets/Levels/*.level.json` by default; see `Scene/LevelSerializer.h`). `scene.get_tree` reports the level's file and whether it has unsaved changes. |
| `scene.list_prefabs` / `scene.create_prefab` / `scene.place_prefab` | Prefabs (`Assets/Prefabs/*.prefab.json`; see `Scene/Prefab.h`). `create_prefab` makes an entity of the level a prefab and its first instance. `scene.load_level` opens a prefab to edit it. |
| `scene.apply_prefab` / `scene.revert_prefab` / `scene.unpack_prefab` | Write what an instance overrides to its prefab, or go back to the prefab: everything, or one entity's name, component or field. Unpacking makes an instance ordinary entities. `scene.get_entity` shows the instance and the overrides under `prefab`. |
| `scene.reload_prefabs` | Reads the prefab files again, after changing them outside the engine. |
| `input.list_actions` | The project's input actions (`Assets/Input.json`; see `Core/InputActions.h`) with their bindings and what they are right now, the connected gamepads and the device used last. |
| `input.simulate` / `input.stop_simulation` | Use a key, a mouse button, the wheel or a gamepad as a player would, also without a gamepad: `input` "Key/Space" or "Gamepad/LeftStick", `value`, and `frames` to let go of it again. In the editor the game must have the input. |
| `editor.select` / `editor.get_selection` | The editor's selection: one or several entities (`entities`), a layer or the level (Editor only). |
| `editor.copy` / `editor.paste` | Copy or cut the selected entities to the clipboard of Windows, and add what is in it to the open level. |
| `editor.play` / `editor.pause` / `editor.step` / `editor.stop` / `editor.play_state` | Play the open level in the editor, pause or resume it, run it frame by frame, and stop, which brings the level back as it was. Each answers with the state (`editing`, `playing`, `paused`), the active level and its file. `editor.step` answers when its `frames` have run. A level cannot be saved while it is playing (Editor only). |
| `editor.canvas_view` | The editor canvas camera: 2D, 3D or UI mode, the 2D center and zoom, the 3D target, distance, yaw and pitch, and whether all collider outlines show (Editor only). |
| `editor.frame` | Fits an entity (with its children), or the whole level, in the canvas view, like the F key (Editor only). |
| `editor.game_view` | The Game window: show it, set its aspect ratio, show collider outlines over it, and give the keyboard and mouse to the game or back to the editor while playing. Answers with the picture's size, the active camera and who has the input (Editor only). |
| `editor.pick` | The entity that a click at a pixel of the canvas would select, and the point that is hit (Editor only). |
| `editor.align_camera` | Moves an entity with a Camera component to where the canvas view is, so it sees the same (Editor only). |
| `editor.gizmo` | The gizmo on the selected entity: operation, world or local axes, snapping (Editor only). |
| `project.get` / `project.set` | The open project: its file, module and settings, and why it cannot be built if so. `project.set` changes settings and saves them (Editor only). |
| `project.build` / `project.build_state` | Build Game: starts it, and tells what it is doing with the last lines of its log, or cancels it. The files on the disk are built, so save the level first (Editor only). |
| `project.new` | Makes a new game in `Projects/Games` from the template and compiles its editor. `project.build_state` follows it (Editor only). |

Everything a user can do in the console (toggled with §) an agent can do with `console_execute`: every command
registered with `Console::AddVar` or `Console::AddFunction` is reachable, nothing has to be registered twice. Command
names are not case sensitive.

All times are milliseconds. Timers are named `Group/Name`. The stats commands compute their numbers from the frame
history (1024 frames by default), so they do not depend on the overlay's statistics window or on `profiler.reset`.
Files are written to `Temp/Profiles` relative to the application's working directory; results include the absolute
path.

A typical session: `engine_launch` (Sandbox) → `profiler_frames` → `profiler_stats` → `profiler_frame` with
`pick: "slowest_cpu"` → change code, rebuild, relaunch → `profiler_measure` to compare → `engine_quit`.

## Launch arguments

| Argument | Effect |
| --- | --- |
| `-noRemoteControl` | The application does not listen. |
| `-project <file>` | Editors and games (`Game1`): open this `.rsproject` file instead of the program's own. A program without the module the project needs refuses it. |
| `-level <file>` | Editors and game players: open this level instead of the last one or the project's start level. A relative path is in the `Levels` folder. |
| `-userFolder <folder>` | Game players: keep the settings and the log there instead of in the usual folder. |
| `-packShaders <file>` | Game players: write every shader that was compiled to this file at the end. Build Game uses it. |
| `-hideWindow` | Game players: do not show the window. |
| `-remoteControlPort <port>` | Listen on this port instead of the first free one in 47600-47615. The bridge only probes that range. |

The remote control is compiled out of Production builds (`RS_REMOTE_CONTROL_ENABLED`).

## Protocol

One JSON object per line over TCP, described in `Core/Remote/RemoteProtocol.h`:

```
-> {"id": 1, "method": "hello", "params": {"magic": "RSEngineRemote", "version": 1}}
<- {"id": 1, "result": {"app": "Sandbox", "pid": 1234, "port": 47600, "frame": 812, ...}}
-> {"id": 2, "method": "profiler.stats", "params": {"limit": 5}}
<- {"id": 2, "result": {...}}          or   {"id": 2, "error": {"message": "..."}}
```

The first request must be `hello`; anything else closes the connection, so stray clients (a browser sending HTTP to
the port) are dropped. The socket is bound to `127.0.0.1` only and never reachable from other machines. There is no
other authentication: any program of the logged in user can connect. `hello` and `commands.list` are answered by the
network thread, so they work while the application is still loading; all other commands run on the main thread.

## Adding commands

Register a command anywhere in the engine or an application, typically next to the feature it controls
(`Profiler/ProfilerRemote.cpp` is the example):

```cpp
#include "Core/Remote/RemoteControl.h"

RS::RemoteControl::RegisterCommand({
        "render.set_vsync",                       // "<feature>.<action>", lower case. Becomes the MCP tool render_set_vsync.
        "Turns vsync on or off.",                 // The tool description the agent reads. Say what it returns.
        R"({"type":"object","properties":{"on":{"type":"boolean"}},"required":["on"]})"   // JSON Schema of the params.
    },
    [](const nlohmann::json& params, RS::RemoteControl::Reply reply)
    {
        SetVSync(params.at("on").get<bool>());
        reply.Ok({ {"vsync", params["on"]} });
    });
```

* The handler runs on the main thread, after the frame. A thrown exception (including nlohmann type errors from
  `params.at(...)`) becomes an error reply.
* To answer later, keep the `Reply` (it is copyable) and call `Ok`/`Error` from a task:
  `RemoteControl::AddFrameTask([=]() mutable { if (!done) return false; reply.Ok(...); return true; })`.
* Nothing changes in the bridge. It reads the command list when it connects, tells the client the tools changed, and
  caches the list next to the exe (`EngineMCP.commands.json`), so the tools are known before any application runs.
* Test commands without a socket with `RemoteControl::ExecuteForTest` (see `UnitTests/Src/Tests/RemoteControlTests.cpp`).
