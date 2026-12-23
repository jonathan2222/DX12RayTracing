# Step 16: Project settings and Build Game

Part of the [game editor roadmap](../GameEditorPlan.md#16-project-settings-and-build-game).

**Done when:** the built folder runs on a clean Windows PC without Visual Studio, and without any path into this repository.

## Today

`Game1Player` in `Production` plays the project, but only on this PC: the paths of the repository are compiled into it, it needs the runtime of Visual C++ and `dxcompiler.dll`, it compiles HLSL files at every start, and it writes its log and settings next to the sources. The project file is edited by hand, and a new game means copying Game1 and changing three premake files.

## Decisions

**1. Shaders are compiled ahead of time, by the game itself.** `Game1Player -packShaders <file>` starts as always, with a hidden window, writes every shader that was compiled into one file, and closes. So nobody keeps a list of shaders and their defines. The packaged game finds its shaders in that file, by path, stages, entry points, defines and the C++ bindings. It has no compiler and no HLSL source. A shader that is not in it is an error in the log that names it. A game must therefore create its shaders when it starts. Shaders for ray tracing are packed also on a GPU without it.

**2. All of the project's assets are copied, and of the engine's only those that are used.** A file too many costs disk space, a missing one breaks the game. Not copied are shaders and files of other programs (`.blend`, `.psd`). Of the engine's assets (180 MB) the game gets those that its levels, prefabs and materials name, those whose file name is in the module's source code, and the two fonts that the engine itself needs.

**3. The compiler is MSBuild of the newest Visual Studio with C++,** which `vswhere` finds. Without one, the editor says what to install. Everything else works without it.

**4. The folder**

| Path | Contents |
|---|---|
| `<Name>.exe` | With the project's icon |
| `Data/Game.rsproject` | Tells the executable that it is a packaged game |
| `Data/Assets`, `Data/Engine/Assets` | See 2 |
| `Data/Shaders.bin` | See 1 |

It is written to `<project>/Build/<Name>`, which git ignores, unless another folder is chosen. It is assembled next to the old one, which is replaced only when everything worked, and only if it was made by Build Game.

**5. One executable without other DLLs.** `Production` links the C++ runtime statically, so no redistributable has to be installed. `dxcompiler.dll` is loaded when it is needed, which is never in a packaged game.

**6. The `Production` player has no path of this repository.** To run it here, it reads them from a small file that the build writes next to it (`Development.txt`), which is not copied.

**7. The player's folder** is `%LOCALAPPDATA%/<Company>/<Name>`, with the settings and the log. `-userFolder` changes it.

**8. The project file gets** a company, an icon (a texture of the project) and a window: size, full screen, vertical sync. They are what a player starts with. What the player changed is kept, until the project's values change. The Project Settings window edits them, and opens the Input and Physics windows that exist already. Every change is saved at once and can be undone, as there.

**9. The build is checked.** At the end the game is started from its new folder for a few frames, with a hidden window and an empty player's folder. If that fails the build fails, and errors in its log are shown.

**10. A new game** is a copy of `Tools/GameTemplate` with the name filled in, in `Projects/Games/<Name>`. The premake script finds every game there. The editor then runs premake, builds `<Name>Editor`, and offers to open it: a game's code is part of its editor, so it cannot be opened in this one.

## Work

1. `Graphics/RHI/ShaderPack.*`, used by `DXShader`. `-packShaders`, `-userFolder`, `-hideWindow`.
2. `RunGame`: packaged games, the player's folder, `Development.txt`. The premake scripts for 5, 6 and 10.
3. `Project`: the new fields, saving, and renaming the icon.
4. `Project/GamePackage.*` (what is copied), `Core/AppIcon.*`, `Project/GameTemplate.*`, `Core/Process.*`, `Project/BuildTools.*` (finds Visual Studio), `Project/GameBuilder.*` (the steps, on a thread).
5. Windows: Project Settings, Build Game, New Game. Remote commands `project.get`, `project.set`, `project.build`, `project.build_state` and `project.new`.
6. Tests for 1, 3 and 4. A test build of Game1, moved away from the repository.

## Not in this step

An installer, signing, a single packed asset file, other platforms, saved games, a settings menu for the player, and building without the source of the engine.
