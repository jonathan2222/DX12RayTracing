# RS Game Editor — Roadmap

What to add to the editor and engine so a game can be made with them: build a level, press Play, and ship the result as its own executable.

> **This is a roadmap, not an implementation plan.** Each step says what it is for, what it roughly contains and when it is done. **Before implementing a step, write a more thorough plan for it**: read the code it touches, answer its "Decide first" questions, and settle the API, file format changes and tests. Do not implement a step from its text here alone.

## How to work through a step

1. Write the detailed plan in `Docs/Plans/<step number>-<name>.md` and link it from the [Steps](#steps) table.
2. Check that this roadmap still matches the code. Earlier steps will have changed things.
3. Implement it, with tests in `Projects/UnitTests`.
4. Set the step's status in the table, and note under [Progress](#progress) what was built, what deviated and what was left out.

## Goals

- Levels made in the editor run in the editor (Play) and in a standalone game, through the same code.
- Game code adds its own components and systems without changes to the engine or the editor.
- Everything placed in a level is data: saved in the level file, shown in Properties, undoable, and reachable from EngineMCP.
- Game1 is remade as an editor-made game, as proof that it works.

## Starting point (December 2026)

| Area | Today |
|---|---|
| Playing | `ECS::SystemContext::isPlaying` and `System::RunsWhileEditing` exist, but the editor always passes `false`. |
| Systems | `Level`'s constructor adds only the `TransformSystem`. Systems have one `Update` per frame. Systems added by hand are lost when a level is loaded, since that makes a new `Level`. |
| Game code | Each game is an executable. The editor links only the engine, so it cannot know a game's components. |
| Assets | One application asset folder and one engine asset folder, set in `RS::Engine`. The editor uses its own, not the game's. |
| Cameras | `CameraComponent` for levels. The editor, Game1 (`Camera2D`) and Sandbox (`Camera`) also have their own. |
| Rendering | `MeshRenderer` and `SpriteRenderer` draw a `Level` from any view-projection matrix. `SceneRenderer` combines them, for several views of a frame at once. |
| Lighting | One directional light and an ambient value, passed as `MeshRenderOptions`. A mesh has a texture and a color, no material. |
| Component fields | bool, int, float, vec2, vec3, vec4 and string. |
| Audio, text, input | `AudioSystem`, `TextRenderer` and `Input` work from code only. Input is keyboard and mouse. |
| Missing entirely | Physics, prefabs, game UI, gamepad, animation, packaging. |

## Decisions

These are the defaults this roadmap uses. Change them here if needed.

1. **Game code is C++ in a static library**, linked into both the game's executable and an editor build for that game. DLL hot reload would need more first: the engine is a static library, so a DLL would get its own copy of every singleton and its own component type ids. See [Later](#later).
2. **Registration is explicit.** A game has one function that registers its components and systems. Static initializers in a static library can be dropped by the linker.
3. **Play runs on the open level and Stop restores a snapshot** (level JSON), as undo does. Changes made while playing are discarded.
4. **Gameplay runs in the fixed update** where it affects physics or game rules. The per-frame update is for input, cameras and visuals.
5. **Editor and game share one runtime path** for updating and drawing a level. The editor adds tools on top and does not have its own version.

## Steps

| # | Step | Depends on | Size | Status |
|---|---|---|---|---|
| | **Part A: play a level** | | | |
| 1 | [Game projects and modules](#1-game-projects-and-modules) | – | M | [Done](Plans/01-game-projects-and-modules.md) |
| 2 | [Level runtime](#2-level-runtime) | 1 | M | [Done](Plans/02-level-runtime.md) |
| 3 | [Play, Pause and Stop](#3-play-pause-and-stop) | 2 | M | [Done](Plans/03-play-pause-stop.md) |
| 4 | [Camera component and Game view](#4-camera-component-and-game-view) | 3 | M | [Done](Plans/04-camera-and-game-view.md) |
| 5 | [Standalone player](#5-standalone-player) | 1, 2, 4 | S | [Done](Plans/05-standalone-player.md) |
| 6 | [Milestone: a slice of Game1](#6-milestone-a-slice-of-game1) | 1–5 | M | [Done](Plans/06-game1-slice.md) |
| | **Part B: what most games need** | | | |
| 7 | [Component fields and stable ids](#7-component-fields-and-stable-ids) | 2 | M | [Done](Plans/07-fields-and-ids.md) |
| 8 | [Prefabs](#8-prefabs) | 7 | L | [Done](Plans/08-prefabs.md) |
| 9 | [Input actions and gamepad](#9-input-actions-and-gamepad) | 3 | S | [Done](Plans/09-input-actions.md) |
| 10 | [Physics](#10-physics) | 2, 7 | L | [Done](Plans/10-physics.md) |
| 11 | [Lights and materials](#11-lights-and-materials) | 4, 7 | L | [Done](Plans/11-lights-and-materials.md) |
| 12 | [Audio components](#12-audio-components) | 4, 7 | M | [Done](Plans/12-audio-components.md) |
| 13 | [Game UI and text](#13-game-ui-and-text) | 4, 7, 9 | L | [Done](Plans/13-game-ui-and-text.md) |
| | **Part C: a comfortable editor, and shipping** | | | |
| 14 | [Asset browser](#14-asset-browser) | 1 | L | [Done](Plans/14-asset-browser.md) |
| 15 | [Multi-select, copy and paste](#15-multi-select-copy-and-paste) | 7 | M | [Done](Plans/15-multi-select.md) |
| 16 | [Project settings and Build Game](#16-project-settings-and-build-game) | 5 | M | [Done](Plans/16-project-settings-and-build-game.md) |
| 17 | [Milestone: Game1 finished and packaged](#17-milestone-game1-finished-and-packaged) | 7–9, 12, 13, 16 | M | [Done](Plans/17-game1-finished.md) |
| | **Part D: more kinds of games** | | | |
| 18 | Skeletal animation | 4, 11, 14 | L | [Parts 1 and 2 of 7 done](Plans/18-skeletal-animation.md) |

S, M and L compare the steps with each other; they are not time estimates.

Do Part A in order. In Part B, step 7 comes first and the rest follow what the game needs: a 2D game wants 8, 9, 12 and 13 early, a 3D game wants 10 and 11. Part C steps can be taken whenever their absence hurts; step 14 is worth doing early if there are many assets.

---

## Part A: play a level

### 1. Game projects and modules

> **Detailed plan:** [Plans/01-game-projects-and-modules.md](Plans/01-game-projects-and-modules.md)

**Goal:** the editor opens a game's project, with that game's components and assets.

**Contents**
- A game module interface: name, and a function that registers components (`ComponentReflection`) and systems.
- Split a game into a static library (its module) and a small executable. Premake helpers so a new game is a few lines.
- An editor target per game that links the module.
- A project file in the game's folder: name, asset folder and start level. The editor sets the asset and level paths from it.

**Decide first**
- One editor executable per game, or one that links every game and picks a module by project? Component names could clash in the second.
- How relative paths are resolved. They now depend on the working directory.
- What happens to a level with components the module does not have. Loading skips them with a warning today, so **saving that level would delete them**. Keeping the unknown data is safer.

**Done when:** a component defined in a game's module can be added in the editor, is saved, and loads again, with no game-specific code in the editor or engine.

### 2. Level runtime

> **Detailed plan:** [Plans/02-level-runtime.md](Plans/02-level-runtime.md)

**Goal:** a level has the right systems however it was made, and gameplay code can change the level safely while it runs.

**Contents**
- A system registry: every new, loaded or restored `Level` gets the engine's and the module's systems, in a defined order.
- `FixedUpdate` on systems, driven by the engine's fixed tick, plus start and stop callbacks for play.
- Deferred create, destroy, add and remove, applied at fixed points in the frame. `Registry::Each` does not allow these for the types it iterates.
- A way for game code to ask for another level. It is loaded between frames, not in the middle of an update.
- Game state that lives outside entities, such as the score, and is reset for each play.

**Decide first**
- The order within a frame: input, fixed updates, update, deferred changes, transforms, extraction for rendering.
- How systems state their order: phases, or explicit before/after.
- Whether visuals interpolate between fixed updates, and where the previous transform is kept.

**Done when:** tests show that a loaded level runs module systems in order, that fixed updates are independent of frame rate, and that entities can be spawned and destroyed from inside a system.

### 3. Play, Pause and Stop

> Detailed plan: [Plans/03-play-pause-stop.md](Plans/03-play-pause-stop.md).

**Goal:** press Play in the editor, watch the level run, press Stop, and be exactly where you were.

**Contents**
- Toolbar buttons and shortcuts for Play, Pause, Stop and stepping one frame.
- A snapshot on Play and a restore on Stop, with `SceneManager::GetSavedState` and `RestoreLevel`. Restoring gives entities new handles, so the selection is restored by position, as `EditorHistory` does.
- `EditorHistory` paused during play, so the running game does not make undo steps.
- Saving, opening and the unsaved changes check handled during play, so a running level can never overwrite its file.
- A clear visual sign that the game is running.
- Remote commands to play, pause, step, stop and read the state, exposed in EngineMCP.

**Decide first**
- Which edits are allowed while playing. Changing values is useful; saving is not.
- What Stop does when the game has loaded another level.
- What happens to sounds and the locked mouse on Pause, on Stop and when a system fails.

**Done when:** after playing a level that moves, spawns and destroys entities, Stop gives back identical level JSON, the same file and unsaved state, and a working undo history.

### 4. Camera component and Game view

> Detailed plan: [Plans/04-camera-and-game-view.md](Plans/04-camera-and-game-view.md).

**Goal:** the level decides what the player sees.

**Contents**
- A `CameraComponent`: perspective or orthographic, field of view or size, near and far, clear color, priority or active flag.
- A shared scene renderer in the engine, taken from `Canvas::RenderScene`: draws a level from a camera into a target. The Canvas, the Game view and the player all use it.
- A Game window that shows the active camera, next to the Canvas, with a choice of aspect ratios.
- Camera icons and frustums in the Canvas, and "align camera to view".
- Input routing: the game gets input only while the Game view is focused, and a key always gives it back to the editor.

**Decide first**
- How the Canvas and Game view share data. Each `MeshRenderer` has its own cache of ray tracing structures, so two of them would build everything twice.
- What to show when the level has no camera.
- How 2D and 3D levels choose sprite order and depth testing.

**Done when:** the Game view shows the level through its camera while the Canvas shows it freely, in 2D and 3D levels, and typing in the editor does not move the player.

### 5. Standalone player

> Detailed plan: [Plans/05-standalone-player.md](Plans/05-standalone-player.md).

**Goal:** the same level runs without the editor.

**Contents**
- A reusable game application in the engine: starts up, reads the project file, loads the start level, updates and draws it. It replaces most of the code in `Game1Main.cpp`.
- A launch argument to start in a given level.
- A fallback for a missing or broken start level: a clear message, not a black window.

**Decide first**
- What stays available in the player: console, profiler overlay, remote control. `Production` already compiles out the profiler and remote control.
- Whether Sandbox moves to it too, or stays a place for rendering experiments.

**Done when:** a level looks and behaves the same in the Game view and in the game's executable.

### 6. Milestone: a slice of Game1

> Detailed plan: [Plans/06-game1-slice.md](Plans/06-game1-slice.md).

**Goal:** find out what is wrong with steps 1–5 before building on them.

**Contents**
- Game1's core as a module and a level: a moving player, spawning enemies, overlap damage, bits to pick up, score and health.
- Simple overlap tests in game code; no physics yet. Text and sounds may still be called from code.
- Keep the old Game1 until the new one replaces it.

**Decide first**
- How Game1's look is kept. It uses its own entity and player shaders, which sprites do not support.
- What "as good as the old one" means, so the milestone has an end.

**Done when:** the slice is playable in the editor and as an executable, and the problems found are written down here and reflected in the steps below.

---

## Part B: what most games need

### 7. Component fields and stable ids

> Detailed plan: [Plans/07-fields-and-ids.md](Plans/07-fields-and-ids.md).

**Goal:** components can describe what games need, including "my target is that door".

**Contents**
- New field types: enum, entity reference, asset reference and lists. Also ranges, tooltips and grouping for Properties.
- A stable id per entity, saved in the level file. Runtime handles change on every load.
- References remapped when entities are duplicated, and handled when their target is deleted.
- Matching widgets: a dropdown, a picker that accepts a drag from the Hierarchy, and a list editor.
- A new level file version, with version 1 files still loading. Remote commands updated for the new types.

**Decide first**
- The id format, and who guarantees that ids are unique within a level.
- How a component holds a reference: a raw handle resolved at load, or an id looked up on use.
- Whether undo and Stop should keep entity ids. If so, selection by position can go away.

**Done when:** a reference survives save, load, duplicate, undo and Play/Stop, and the existing levels still open.

### 8. Prefabs

> Detailed plan: [Plans/08-prefabs.md](Plans/08-prefabs.md).

> Plan this step more thoroughly before implementing it.

**Goal:** make an enemy once, place it many times, and spawn it from code.

**Contents**
- A prefab file holding an entity tree, in the same JSON form as levels.
- Creating a prefab from a selection, placing one in a level, and spawning one from a system.
- Instances linked to their prefab, with per-instance overrides shown in Properties, plus apply and revert.
- Editing a prefab on its own.
- Game1's enemy table (`Module/Systems.cpp`) replaced by prefabs that the spawner chooses from. Until then, changing an enemy means building and restarting the editor.

**Decide first**
- How far to go in the first version. Copies without a link are far simpler; linked instances with overrides are what makes prefabs valuable.
- Whether prefabs may contain prefabs. This is hard to add later if the file format does not allow for it.
- How the ids inside a prefab become the ids of an instance. An id is unique in its level (step 7), so each instance needs its own, and references within it must follow. `Level::DuplicateEntity` does the same for copies.
- How an override names its entity and field when the prefab has changed since.

**Done when:** changing a prefab changes its instances in every level, except for overridden fields, and Game1's enemies are spawned from prefabs.

### 9. Input actions and gamepad

> Detailed plan: [Plans/09-input-actions.md](Plans/09-input-actions.md).

> Plan this step more thoroughly before implementing it.

**Goal:** game code asks for "Jump", not for the space bar.

**Contents**
- Named actions (buttons) and axes (1D and 2D), bound to keyboard, mouse and gamepad.
- Gamepad support with dead zones and connect and disconnect.
- Bindings saved in the project and edited in the editor. Rebinding by the player can follow.
- Correct button presses in fixed updates: none missed and none seen twice.

**Decide first**
- GLFW's gamepad API or XInput. GLFW is already a dependency; XInput adds rumble.
- Whether there are input contexts (menu, gameplay) from the start.

**Done when:** Game1 plays with keyboard and gamepad without the game code knowing which is used.

### 10. Physics

> Detailed plan: [Plans/10-physics.md](Plans/10-physics.md).

**Goal:** things collide.

**Contents**
- Collider and rigid body components, triggers, and collision layers.
- A physics system in the fixed update that syncs with the entity transforms.
- Enter and exit events, plus raycasts and overlap tests for game code. Game1 has its own box test and its own list of what is touched.
- Drawing between two fixed updates (interpolation). Without it, bodies move unevenly on displays faster than the fixed rate. Game1 avoids this by moving things per frame.
- Collider outlines in the Canvas, and a debug view while playing.
- A character controller, if the target game needs one.

**Decide first**
- 2D, 3D or both. The likely choices are Box2D for 2D and Jolt for 3D. **Pick from the game being made**, and do not build both at once.
- Who owns the transform of a moving body, and what parenting and scaling mean for it.
- Whether physics uses the engine's `JobSystem` or its own threads.

**Done when:** a level with falling, stacked and trigger bodies behaves the same on every run on the same machine, and Stop restores it.

### 11. Lights and materials

> Detailed plan: [Plans/11-lights-and-materials.md](Plans/11-lights-and-materials.md).

**Goal:** a scene is lit and given its look in the editor.

**Contents**
- Light components: directional first, then point and spot. Ambient or sky as a level setting.
- A material asset: base color, roughness, metallic, normal and emissive, with textures. A material per submesh.
- `MeshComponent` refers to materials. Levels with only a texture and color still work.
- An updated mesh shader and batching by material. Tangents for normal maps.
- HDR targets with tone mapping, and shadows for more than one light.

**Decide first**
- Forward, clustered forward or deferred, and how many lights to aim for.
- What GPUs without inline ray tracing do for shadows. They have none today.
- How to split the work: light components with the current shading are a useful first part on their own.

**Done when:** a level's lights and materials are edited live in the Canvas and look the same in the player. **Write the detailed plan with [RendererPlan.md](RendererPlan.md) at hand.**

### 12. Audio components

> Detailed plan: [Plans/12-audio-components.md](Plans/12-audio-components.md).

**Goal:** sounds are placed and triggered as part of a level.

**Contents**
- An audio source component (file, volume, loop, play on start, 2D or 3D) and a listener, usually on the camera.
- A simple call for one-shot sounds from game code.
- Volume groups such as music and effects.
- Play, Pause and Stop respected by every sound. Systems are not told about a pause: Game1's music system has to run while editing to notice it.
- Loading in the background. Today a whole song is decoded on the main thread the first time Play starts.

**Decide first**
- Whether to keep the current back end. **It uses one thread per sound, assumes stereo files and has a known leak when streaming**, so many short sounds need a mixer first. Compare fixing it with a library such as miniaudio.

**Done when:** Game1's music and effects come from components, and rapidly repeated sounds cause no stutter or leaks.

### 13. Game UI and text

> Detailed plan: [Plans/13-game-ui-and-text.md](Plans/13-game-ui-and-text.md).

**Goal:** a HUD and menus made in the editor.

**Contents**
- A text component, in the world and on screen.
- Screen-space UI: anchors, images, text, buttons and progress bars, scaled with the resolution.
- Mouse, keyboard and gamepad navigation. UI consumes the input it uses.
- UI shown in the Game view and editable in the Canvas.
- Replaces `GameText` (step 6), which is text drawn from code every frame.
- Text with smooth edges: the shader keeps or drops whole pixels.
- Starting a new game. `GameState` survives loading a level, so Game1 clears its score itself.

**Decide first**
- UI as entities in the level, or as its own asset type. Entities reuse the Hierarchy, Properties, undo and prefabs.
- What `TextRenderer` must gain. It handles single-byte characters with one texture per glyph, placed in whole pixels from the bottom left. Player-facing text needs Unicode, alignment, wrapping and a glyph atlas.
- ImGui stays a tool for developers and is not used for game UI.

**Done when:** Game1 has a HUD, a main menu and a game over screen, readable at 720p and 4K.

---

## Part C: a comfortable editor, and shipping

### 14. Asset browser

> Detailed plan: [Plans/14-asset-browser.md](Plans/14-asset-browser.md).

**Goal:** see and use the project's assets instead of typing file names.

**Contents**
- A window with folders, search, filters and thumbnails for textures, meshes, levels, prefabs, sounds and materials.
- Dragging an asset into the Canvas, the Hierarchy or a field.
- Importing by dropping files on the window. Create, rename, move and delete.
- Reloading an asset when its file changes. A `FileWatcher` exists and shaders already reload.

**Decide first**
- **How assets are identified.** They are file names today, so renaming a file breaks every level using it. Either ids in sidecar files, or a rename that updates all references.
- Whether imported assets are converted to an engine format. That affects load times and step 16.
- Where thumbnails are cached.

**Done when:** a level can be built without typing a file name, and renaming an asset breaks nothing.

### 15. Multi-select, copy and paste

> Detailed plan: [Plans/15-multi-select.md](Plans/15-multi-select.md).

**Goal:** edit many entities at once.

**Contents**
- Ctrl and Shift selection in the Hierarchy, and box selection in the Canvas.
- Gizmo, delete, duplicate, reparent and Properties working on several entities, with mixed values shown.
- Copy, cut and paste, also between levels.

**Decide first**
- `EditorSelection` holds one entity and is used across the editor, the undo history and EngineMCP. Choose how it changes without breaking the remote commands.
- The gizmo's pivot: the last selected entity, the center, or each its own.
- What pasting does with references to entities that were not copied.

**Done when:** moving, editing or deleting twenty entities is one action and one undo step.

### 16. Project settings and Build Game

> Detailed plan: [Plans/16-project-settings-and-build-game.md](Plans/16-project-settings-and-build-game.md).

**Goal:** one button makes a folder that runs on another PC.

**Contents**
- A Project Settings window: name, icon, start level, window and graphics defaults, input actions, collision layers.
- Creating a new game project from the editor, from a template.
- Build Game: compiles the `Production` configuration, copies the executable, DLLs and needed assets, and reports errors in the editor.
- A writable folder for the player's settings, logs and later saves. The install folder may be read-only.

**Decide first**
- Shaders: shipping the source with the DXC compiler, or compiling them ahead of time. Ahead of time starts faster and hides the source.
- Copying every asset, or only those the levels use. Assets named only in code are easy to miss.
- Which compiler toolchain the editor calls, and what it does when there is none.

**Done when:** the built folder runs on a clean Windows PC without Visual Studio, and without any path into this repository.

### 17. Milestone: Game1 finished and packaged

> Detailed plan: [Plans/17-game1-finished.md](Plans/17-game1-finished.md).

**Goal:** a complete small game, made with the editor and shipped with it.

**Contents**
- Game1 from main menu to game over and back, using prefabs, input actions, audio components and game UI.
- The old Game1 code removed, and `Game1Player` renamed to `Game1`.
- A short guide, `Docs/MakingAGame.md`, on making a new game from scratch.

**Decide first**
- The feature list of the finished game. Keep it small.

**Done when:** someone who did not work on it can play the packaged build, and can follow the guide to make an empty game of their own.

---

### Step 17: Game1 finished and packaged (December 2026)

**Built:** as [planned](Plans/17-game1-finished.md). Game1 explains itself in the main menu, gets harder, has four enemies, gives health back for bits, can be paused, and keeps the best score and whether music and sounds are on. All of it but the rules is in its levels and prefabs. The old Game1 is gone, and the game's program is called `Game1`. [MakingAGame.md](MakingAGame.md) goes from an empty project to a folder to give away.

The engine got `SceneManager::SetTimeStopped` for a game's own pause menu, and Escape no longer closes a game that uses the key.

**Changed along the way**
- An enemy costs health only if it survives the hit. With the old rule every kill cost more than its bits could give back.
- The balance is measured: a hidden test, `[Game1Balance]`, plays the real level with two simple players. One that does nothing lasts 30 to 60 seconds, with hardly a kill. One that aims and collects bits lasts 1 to 2 minutes, with 10 to 30 kills.
- Up and down in a menu also reach small buttons that are side by side below a wide one.
- The volumes that a game sets are put back when it stops playing.
- The programs of all games are called `<Module>` instead of `<Module>Player`, also those made with New Game.

**Left out**
- Game1 looks as simple as before: no new art, music or effects.
- The [release checklist](ReleaseChecklist.md) is not done for Game1. Its font is still Arial, the licenses are not in its folder, and it was only tried on the PC that built it.

## Later

Not needed for a first game. Each needs its own place in the roadmap, and its own plan, when a game asks for it:

- **Animation:** sprite sheets and an animation editor. Skeletal animation is [step 18](Plans/18-skeletal-animation.md). A 2D game may want sprite sheets as early as Part B.
- **Particles.**
- **Saved games.** Step 7's stable ids make this easier.
- **Navigation:** pathfinding and navigation meshes, after physics.
- **Faster iteration on game code:** DLL hot reload or a scripting language. Step 6 showed no need yet: numbers in component fields can be tuned while playing, and prefabs (step 8) will cover most of the rest.
- **Tilemaps, terrain, level streaming and networking.** Networking changes the design of step 2, so decide early if a game will need it.

## Progress

### Step 1: Game projects and modules (December 2026)

**Built:** as [planned](Plans/01-game-projects-and-modules.md). `Game1Editor` opens `Game1.rsproject` with the `Player` component from `Game1Module`. Unknown components and fields are kept through load, undo and save.

**Deviated**
- The compiled-in paths use `RepositoryRoot` in `premake5-helper.lua`, not `%{wks.location}`: Premake makes that relative to the project inside defines. The unit tests' asset path had the same problem and is fixed.
- The log joins all warnings per component name, also those about fields. `LevelLoadResult::warningSummary` holds them.
- The active project is available as `Project::GetActive()`.

**Left out:** nothing. A game's executable does not use the module or the project file until steps 5 and 6.

### Step 2: Level runtime (December 2026)

**Built:** as [planned](Plans/02-level-runtime.md). Every level gets the engine's and the module's systems, which run in phases, in fixed updates and in the update. Systems change the level through `LevelCommands` and ask for another one with `SceneManager::RequestLevel`. `GameState` holds what outlives a level.

**Deviated:** nothing.

**Left out**
- Visuals are not interpolated between fixed updates. The plan says how to add it when a game needs it.
- No game has systems yet, and the editor never plays: steps 3 and 6. Until then only the unit tests run this code while playing.

### Step 3: Play, Pause and Stop (December 2026)

**Built:** as [planned](Plans/03-play-pause-stop.md). The menu bar has Play, Pause, Step and Stop (F5, F6, F7, Shift+F5), and the same as remote commands. Stop brings back the level, its file, its unsaved state, the selection and the undo history.

**Deviated**
- `Input` needed two fixes. A game that had locked the mouse got no keys, so Escape could not stop it. A key released after ImGui took the input back stayed down for the game.

**Left out**
- The game gets keys only while it has locked the mouse, until the Game view of step 4.
- Sounds keep playing on Pause and Stop unless their system stops them, until step 12.

### Step 4: Camera component and Game view (December 2026)

**Built:** as [planned](Plans/04-camera-and-game-view.md). The Game window shows the level through its active camera. Play gives it the keyboard and mouse, and Escape gives them back to the editor.

**Deviated**
- Escape no longer stops the game. Stop is Shift+F5 or the button.
- `Input` missed keys and buttons that were pressed and let go within one frame when asked for the rising edge. It now sees them.

**Left out**
- A camera preview in the Canvas. Undock the Game window to see both at once.
- Sandbox and Game1 still combine the renderers themselves. Step 5 uses `SceneRenderer` in the player.

### Step 5: Standalone player (December 2026)

**Built:** as [planned](Plans/05-standalone-player.md). `RS::RunGame` is a whole game from a module and a project file. `Game1Player` plays Game1's levels with it. `-level <file>` picks the level, also in the editor.

**Deviated**
- `Game1Player` is a new executable. It does not replace the code in `Game1Main.cpp` until step 6 moves the game over.
- Game1's `Main` level got a camera. Without one the player had nothing to show.

**Left out**
- Drawing text from a module. `TextRenderer` is set up neither in the player nor in the editor, which step 6 has to solve.

### Step 6: A slice of Game1 (December 2026)

**Built:** as [planned](Plans/06-game1-slice.md). Game1's rules are components and systems in `Game1Module`, and `Main.level.json` is the game. It plays in the Game view and in `Game1Player`, with a game over screen the old game did not have. The engine got `GameText` and `GetMousePosInLevel`.

**Deviated**
- The old `Game1` and the name `Game1Player` stay until step 17, not until this step.

**Problems found**
- Game code could not draw text or find the mouse in the level. Both are solved, the text until step 13.
- Stopping a paused sound did not rewind it, and deleting a sound could free what its thread was using. Fixed.
- Enemies are written in C++ (step 8), the space bar is named in the code (step 9), and nothing tells a system about a pause (step 12).
- Things that move in fixed updates need interpolation (step 10).
- Textures have no mipmaps, so a sprite drawn much smaller than its texture looks rough. Not in a step yet: take it with step 11, or earlier if a game needs it.
- The rules are the old game's, and they are hard: every hit costs health and nothing gives it back. Balancing is for step 17.

### Step 7: Component fields and stable ids (December 2026)

**Built:** as [planned](Plans/07-fields-and-ids.md). Components can have enums, entity references, assets and lists, with ranges, tooltips and groups. Every entity has an id that is saved with the level (file version 2) and kept by undo and Stop. The remote commands use the same id.

**Changed along the way**
- The Hierarchy selects an entity when the mouse button is released, so that dragging one to a reference does not change what Properties shows.
- Undo steps are named by comparing ids, so moving and renaming are told apart.
- Game1's spawner has a reference, "Fly Past": which entity the enemies fly past.

**Left out**
- Lists of structs, which a list of enemy types with chances would need. Add them with step 8 if the spawner asks for it.
- Stable ids for layers. A layer that is selected is still found by its position after undo.

### Step 8: Prefabs (December 2026)

**Built:** as [planned](Plans/08-prefabs.md). An entity with its children can be saved as a prefab and placed many times. An instance is saved as its prefab and what differs from it (level file version 3), so it follows the prefab except for what was changed on it. Properties shows those changes and applies or reverts them. Prefabs can contain prefabs. Code spawns them with `LevelCommands::SpawnPrefab`, and Game1's enemies are the prefabs `Square` and `Circle`.

**Changed along the way**
- Game1's spawner has a list of prefabs to pick from. Listing one twice makes it twice as common, which replaced "Circle Chance" and the list of structs step 7 mentioned.
- Entities that belong to a prefab cannot be moved within an instance. Unpack the instance first.

**Left out**
- Undoing what "Apply" and saving write to a prefab's file.
- Thumbnails and dragging prefabs from a list, which belong to the asset browser.
- Noticing prefab files that change outside the editor. `scene.reload_prefabs` reads them again.
- Reusing spawned entities (pools).

### Step 9: Input actions and gamepad (December 2026)

**Built:** as [planned](Plans/09-input-actions.md). Game code asks for actions by name (`InputActions::WasPressed("Restart")`), in `Update` and `FixedUpdate` alike. They are bound to keyboard, mouse and gamepad in `Assets/Input.json`, which the editor's Input Actions window edits, also by pressing the input. Game1 is played with the mouse, the keyboard or a gamepad, and its prompt names the right button. The `input.*` remote commands play without any of them.

**Changed along the way**
- Game1's player still goes straight to the mouse, which no action describes, so its code asks where the mouse is and whether it is in use. "Move" is what keys and sticks do.
- What is changed in the Input Actions window while playing is kept after Stop and is a step to undo. Other changes made while playing are not steps.
- Several steps of the mouse wheel in one frame now add up. Before, only the last one counted.

**Left out**
- Trying a real controller. Only simulated ones were used, so what GLFW reports for a real one is untested.
- Input contexts, rumble, several players and rebinding by the player.
- Names of keys that are not ASCII in the game's text, such as "Å", which `GameText` cannot draw yet.

### Step 10: Physics (December 2026)

**Built:** as [planned](Plans/10-physics.md), in 3D with Jolt 5.7.0 (`Externals/JoltPhysics`, a submodule). An entity with a Collider is solid, and with a Rigid Body too it falls, or is moved by the game and pushes others. Game code asks `PhysicsSystem::GetWorld(context)` for this step's events, rays and overlaps, and for pushes. Collision layers are the project's (`Assets/Physics.json`, the Physics window). `Assets/Levels/Physics.level.json` has a ramp, a stack, a falling pile and a trigger, and a test plays it twice: every position and every event is the same, and Stop restores it.

**Changed along the way**
- What physics moves is drawn between its last two steps, so it is smooth at any frame rate. `GetRenderMatrix` (`Scene/Systems.h`) says where. A camera that follows a body from code should use it, in `Late`.
- The same result does not depend on the number of worker threads or on the order entities have in memory. It is not promised between build configurations or computers.
- `GetEulerAngles` moved from the Canvas to `Scene/TransformMath.h`, and is now exact near 90 degrees.
- Gravity is in world units, 9.81 by default. A level where a unit is a pixel, like Game1's, needs far more.

**Left out**
- Joints, a character controller, shape sweeps and one-way platforms.
- Physics in Game1. It keeps its own box tests, as decided.

### Step 11: Lights and materials (December 2026)

**Built:** as [planned](Plans/11-lights-and-materials.md). Light is a component: directional, point or spot, with ray-traced shadows. The level has its ambient light (sky and ground) and exposure. A material is a file in the Materials folder with color, metal, roughness, normal map and own light, and a mesh takes one for each of its material slots. The Materials window makes and edits them live, with undo, and the Canvas shows where lights are and how far they reach. `Assets/Levels/Lights.level.json` shows all of it, and looks the same in the Canvas, the Game window and the player.

**Changed along the way**
- Meshes are drawn in high dynamic range and tone mapped. Clear colors, sprites and text are not, so 2D games look exactly as before.
- Every existing 3D level looks a little different: colors are now lit as linear light. A level without any Light gets a sun, so it is not dark.
- FBX files now load all their meshes, with a material slot for each material in the file. Before, only the first mesh was loaded.
- Textures on meshes have mip levels.
- Material edits are saved when the mouse is let go, not with the level: other levels use the same file. Undo writes the file again.

**Left out**
- Shadows on GPUs without inline ray tracing: lights shine through things there.
- More than 64 lights in one view: the nearest are used.
- A sky and reflections. Metal therefore is dark where no light is mirrored in it.
- Transparent meshes, bloom, soft shadows, compressed textures, and light on sprites.
- Making materials from what an FBX file says about its own.

### Step 12: Audio components (December 2026)

**Built:** as [planned](Plans/12-audio-components.md), with miniaudio 0.11.26 (`Externals/miniaudio`, one file) instead of PortAudio. A Sound component plays a file when the level starts or when the game calls `SoundSystem::Play(context, entity)`; `SoundSystem::PlayAt` plays one at a place without an entity. 3D sounds are heard from the active camera or a Listener. Effects, Music and Interface have a volume each. Pause freezes every sound and Stop ends it. The editor plays sound files next to their name, shows how far a 3D sound is heard, and can mute the game. Game1's music and its hit sound are components in `Main.level.json`. A test plays 11000 sounds in a row: at most 8 of them are heard at once, and memory does not grow.

**Changed along the way**
- A sound at the listener itself has no side; it gets one with the distance, up to its Min Distance. Otherwise it jumps in loudness when it passes.
- The preview in the editor is turned down. Game1's song is played at 2% in the game, so the file itself is very loud.

**Left out**
- Volumes that are saved for the player, until there is a menu to set them.
- Reverb and other effects, sounds behind walls, music that goes on across levels, random variations, and ogg files.

### Step 13: Game UI and text (December 2026)

**Built:** as [planned](Plans/13-game-ui-and-text.md). A Text component shows text in the level, or on the screen together with a UI Element, which has anchors, a position and a size in pixels of a 1920 x 1080 picture. UI Image, UI Progress Bar and UI Button are components of the same entity. `UISystem::WasClicked(context, "Play")` tells the game about a click with the mouse, a key or a gamepad; what the UI uses, the input actions do not see. The Canvas has a UI view to select, move and resize elements, and menus to add them; Properties has common anchors. `SceneManager::RequestQuit` ends the game, or play in the editor. Letters are kept as distance fields in one atlas (`FontCache`), so text is smooth at every size and readable at 720p and 4K. Letters several hundred pixels high get slightly rounded corners. `TextRenderer` and `GameText` are gone. Game1 starts in `Menu.level.json`, and its HUD and game over screen are entities in `Main.level.json`. `ui.state` lists the UI for the remote control.

**Changed along the way**
- A drag in the UI view moves the selected element, also when another one is on top of it; a click without a drag selects the one on top. Without this the label of a bar was moved instead of the bar.
- An element that shows nothing, such as a group, is selected in the Hierarchy only. The HUD's group covers the whole picture and took every click.

**Left out**
- Sliders, check boxes, text fields, scrolling, lists that place their elements, and animation.
- Images whose corners keep their size, outlines and shadows, several styles in one text, and scripts that are written from right to left or join their letters.

### Step 14: Asset browser (December 2026)

**Built:** as [planned](Plans/14-asset-browser.md). The Assets window shows the project's and the engine's files as folders with thumbnails, with a filter by name and kind. Assets are dragged onto the Canvas, the Hierarchy or a field, and an entity dragged into the window becomes a prefab. The lists of asset fields have a filter and thumbnails too. Files are imported from a dialog or by dropping them from Explorer. Renaming or moving an asset updates the levels, prefabs, materials and project file that name it, and the open level with its undo history. Deleting shows what uses the asset and moves it to the recycle bin. Files that are changed outside the editor are loaded again within about a second. The remote control can do the same with `asset.*`, `editor.place_asset` and `editor.show_asset`.

**Changed along the way**
- Paths are UTF-8 everywhere. Before, a file name with a letter such as å did not work in every place.
- A mesh from a file is placed at the size of a new sprite, whatever unit the file uses.
- Escape in a popup, a text field or a drag no longer closes the editor.

**Left out**
- Names in C++ code are not found when an asset is renamed, and renaming a file in Explorer still breaks what uses it.
- Undoing a rename, selecting several assets, settings for each imported file, and conversion to faster formats.
- Thumbnails on disk, and pictures of sounds.

### Step 15: Multi-select, copy and paste (December 2026)

**Built:** as [planned](Plans/15-multi-select.md). Several entities can be selected with Ctrl and Shift in the Hierarchy, and with Ctrl, Shift or a box in the Canvas and its UI view. They are moved, turned, scaled, dragged in the Hierarchy, duplicated and deleted together, and each is one undo step whose label says how many changed. The gizmo works around the middle of them, or for each around its own origin. Properties shows the components that all have, and marks fields that differ. Copy, cut and paste use the clipboard of Windows, and work between levels. The remote control has `editor.copy` and `editor.paste`, and `editor.select` takes several entities.

**Changed along the way**
- A right-click on a field that differs gives all entities the value of the main one.
- A selection made by a remote command is recorded together with what the command changed. Before, pasting that way became two steps.
- Dragging an entity in the Hierarchy still keeps its position relative to the parent, so it moves in the world. Pasting keeps its place in the world.

**Left out**
- Selecting several layers or assets, groups, aligning and distributing, and changing several prefab instances back at once.
- Lists that differ cannot be edited for several entities.

### Step 16: Project settings and Build Game (December 2026)
**Built**
- **Project Settings** (File menu): name, company, icon, start level and window (size, full screen, borderless, vertical sync) of the project file. Changes are saved at once and can be undone. Buttons open the Input and Physics windows. Renaming a texture also changes the project's icon.
- **Build Game** (File menu, `GameBuilder`): compiles the `Production` player, packs its shaders, copies the assets it needs, gives the program its name and icon, and starts it once to check it. Progress, the log, Cancel, Run and Show in Explorer are in the window. The work is done on a thread, so the editor stays usable. The old folder is only replaced when the new one works.
- **The game's folder**: `<Name>.exe` and `Data` with the project, its assets, the engine assets that something uses, and `Shaders.bin`. It needs no compiler, no Visual C++ redistributable and nothing of this repository. The settings and the log of a player are in `%LOCALAPPDATA%/<Company>/<Name>`.
- **New Game** (File menu, `GameTemplate`): a game with a level, a player to move, a module, an editor and a player, from `Tools/GameTemplate`. The premake script finds every folder in `Projects/Games`.
- Remote commands: `project.get`, `project.set`, `project.build`, `project.build_state` and `project.new`.

**Changed along the way**
- Programs in a folder with letters that the PC's code page does not have (or `Å`, for some) crashed at the start, and their fonts did not load. Paths, the PC's name and the user's name are UTF-8 everywhere now.
- `Production` links the C++ runtime statically, and its programs do not contain the paths of the source files.
- F11 back from full screen restores the size of the window. Borderless full screen works.

**Left out**
- The default font is Arial. Its license does not allow giving it away with a game: replace `Assets/Fonts/arial.ttf` with a free font before a game is released. The licenses of the libraries are not copied to the game's folder either. [ReleaseChecklist.md](ReleaseChecklist.md) lists everything to do before a release.
- No installer, no signing (Windows warns about an unknown publisher), no packed or encrypted assets, and only Windows x64.
- All of the project's assets are copied, also those that nothing uses. Engine assets whose names are put together in C++ are not found; put those in the project.
