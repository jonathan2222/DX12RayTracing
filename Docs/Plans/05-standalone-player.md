# Step 5: Standalone player — Implementation Plan

Step 5 of the [game editor roadmap](../GameEditorPlan.md#5-standalone-player). The same level runs without the editor.

**Done when:** a level looks and behaves the same in the Game view and in the game's executable.

## Scope

| In this step | Not in this step |
|---|---|
| `RS::RunGame`: a whole game application from a module and a project file | Packaging: files next to the executable, a writable settings folder (step 16) |
| `Game1Player`, an executable that runs Game1's levels | Replacing the old Game1 (step 6) |
| `-level <file>`, also in the editor | A level menu, or changing the project's start level in the editor |
| An error screen for a level that cannot be loaded and for a system that fails | Reporting crashes |

## Decisions

**1. The player is a function in the engine, `RS::RunGame`,** as `RSE::RunEditor` is for the editor. A game's `main` is one line.

**2. The new executable is called `Game1Player`.** The old `Game1` stays until step 6 replaces it, and takes the name then.

**3. What the player keeps from development:**

| Tool | Debug, Release | Production |
|---|---|---|
| Console (§) | Yes | Yes, until step 16 decides |
| Errors as notifications | Yes | No, only in the log |
| Profiler overlay, remote control | Yes | Compiled out already |
| Console window | Yes | No |

Remote control means that EngineMCP can read and change a running game with the `scene.*` commands.

**4. Problems are shown, not only logged.** The player has an error screen with the reason and two buttons: try again (or start over) and quit. It appears when the start level is missing or broken, when the project has no start level, and when a system fails, which pauses the game. A level without a camera says so on the black picture.

A level that the game asks for while it runs and that cannot be loaded is logged, and the current level goes on, as in the editor.

**5. The exit code says whether the game worked.** It is not 0 if the project could not be opened, or if the error screen was up at the end. With `-quitAfterFrames` a script can then check that a level runs.

**6. The picture fills the window.** It is what the Game view shows with the aspect ratio "Free".

**7. Escape closes the player,** as in every application of the engine, until games have menus (step 10). In the editor it gives the input back.

**8. The player has its own config file**, `Config/Player.cfg` next to the editor's, so their window sizes do not mix.

**9. Sandbox stays as it is.** It is for rendering experiments and has no project.

## Design

| File | What |
|---|---|
| `Project/GameApp.h` | `GameAppDesc`, `RunGame`: startup, the window, drawing, the error screen, shutdown |
| `Project/GamePlayer.h` | `GamePlayer`: loads and plays the start level and knows what went wrong. No window, so tests can use it. |
| `Project/Project.h` | `Project::OpenAtStartup`: `-project`, the module check and the message box, moved from `EditorApp.cpp` |
| `Core/Display.h` | `DisplayDescription::LoadFromConfig` and `SaveToConfig`, which every application had a copy of |
| `Scene/SceneManager.h` | `GetSystemError`: why the game was paused |
| `premake5-helper.lua` | `GameExecutable` |

The player updates with `SceneManager::FixedUpdate` and `Update`, and draws with `FindActiveCamera`, `MakeCameraView` and `SceneRenderer`: the same calls as the editor, in the same order.

## Tests

| Test | Checks |
|---|---|
| Player | Starts a level, runs its systems, starts over, and shows an error for a missing, broken or unnamed level and for a failing system |
| Trying again | After the file is fixed |
| Project and module | A project for another module is refused |

By hand: `Game1Player` next to the editor's Game view, in 2D and 3D, resized, with `-level`, and with a missing and a broken level. A Production build too.

## For later steps

- **Step 6** moves the old Game1 to the player. Game code cannot draw text yet: `TextRenderer` is not set up in the player or the editor, and a module has no place to draw from.
- **Step 16** decides about the console in Production, and moves the engine's assets, the settings and the logs.
