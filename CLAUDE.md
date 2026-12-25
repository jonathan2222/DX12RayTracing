# Runestone Engine

A game engine for Windows in C++20 with DirectX 12, an editor, and games made with it. `RS` in the code stands for Runestone.

## Commands
Run them from this folder. In Git Bash: `cmd //c "Tools\\Build.bat Debug"`.

| Task | Command |
|---|---|
| Make the solution (`Runestone.slnx`) | `.\premake5.exe vs2026` |
| Build everything | `Tools\Build.bat Debug` (or `Release`, `Production`) |
| Build one project | `Tools\Build.bat Debug Game1Editor` |
| All tests | `Tools\Test.bat Debug` (or `Release`, `Production`) |
| Some tests | `Tools\Test.bat Debug "[Prefab]"` (Catch2 names and tags) |
| Smoke test | run a program with `-quitAfterFrames 100 -noSound`, in its project's folder (`Projects/Editor`, `Projects/Games/Game1`) |

- **After adding, removing or renaming a source file, run Premake again.** The `.vcxproj` and `.slnx` files are generated and not in git.
- Programs are in `Build/bin/<Config>-windows-x86_64-x64/<Project>/`. A build cannot replace a program that is running (LNK1104, LNK1168): close it first, but only if you started it.
- Debug and Release are for development. Production is what players get: no profiler, no remote control, no shader compiler.
- Every program logs to `Debug/Logs/` here, the games too. A packaged game logs to the player's folder instead. The log has a callstack after a failed assert: look there first after a crash.
- A program that you start yourself, without `engine_launch`, needs `-noErrorDialogs` (or `-quitAfterFrames`, which does the same). Else a failed assert opens a dialog, and the program waits behind it for a click. `engine_launch` and the tests do it themselves.

## Where things are
- `Projects/Engine/Src/`: the engine, a static library. `ECS/`, `Scene/` (levels, components, prefabs, UI and the level's renderers), `Graphics/RHI/` (the graphics API's interface), `DX12/` (its implementation), `Render/` (render graph, materials, fonts), `Physics/` (Jolt), `Audio/`, `Core/` (loop, input, config, jobs, remote control), `Project/` (game projects, Build Game, New Game).
- `Projects/Editor/Src/`: the editor (ImGui). `Windows/Canvas.cpp` is the level view. `EditorStyle.cpp` has its colors and icons: use those, and `ICON_FA_CIRCLE_PLUS` for a plus. The pictures in `Assets/Editor/` are made by `Assets/ConceptArt/CutIcons.py`.
- `Projects/UnitTests/Src/Tests/`: Catch2 tests, also of Game1's rules.
- `Projects/Games/Game1`: the example game. `Tools/GameTemplate`: what New Game copies.
- `Assets/Shaders/`: the engine's shaders. `.rshader` is HLSL with bindings from a C++ struct (`Graphics/RHI/RHIShaderBindings.h`).
- `Externals/`: other people's code, most of it submodules. Do not change it.

Read the one that fits the task:
- `Docs/MakingAGame.md`: making a game, and its components and systems.
- `Docs/EngineMCP.md`: controlling a running program, and adding commands.
- `Docs/GameEditorPlan.md`, with `Docs/Plans/`: how each part of the editor and the runtime was designed, and what was left out.
- `Docs/RendererPlan.md`, `Docs/Profiler.md`, `Docs/ReleaseChecklist.md`.

## Games in repositories of their own
`Projects/Games/PaperFront` is another git repository inside this one, and ignored here. Commit the game's files there (`git -C Projects/Games/PaperFront ...`) and the engine's files here. Never put a game's code in the engine: add a general feature to the engine and use it from the game.

## Code
- Follow the file you are in. Most use tabs; a few older ones, such as `Editor.cpp`, use 4 spaces. Braces are on their own line.
- Names: `PascalCase` types and functions, `camelCase` variables, `m_`, `s_` and `p` for members, statics and pointers (`m_pDevice`).
- `.cpp` files start with `#include "PreCompiled.h"`. Engine includes start at `Projects/Engine/Src` (`"Scene/Level.h"`).
- Namespaces: `RS` for the engine, `RSE` for the editor, and the game's name for a game.
- Log with `RS_LOG_INFO`, `RS_LOG_WARNING` and `RS_LOG_ERROR`. `RS_ASSERT` is for mistakes in the code, not for what a user or a file can cause: it stops the program, in Production too.
- Comments are short and in plain English. They say why, or what is not obvious. A class with rules has them in a comment above it.
- The build has no warnings. Keep it so.
- Y is up, the coordinate system is right-handed, and depth is reversed (near = 1, far = 0). In the editor's 2D view at 100%, a world unit is a pixel.
- A component is a plain struct, and a system has the behavior. Fields are registered for the editor and the level files (`Scene/ComponentReflection.cpp`; a game does it in its module).

## Tests
- Add a test for a new feature or a fixed bug, next to the similar ones. GPU tests are tagged `[gpu]` and read pixels back.
- Before you call something done, build and test Debug, Release and Production. Code can compile in one and not in another.
- What is seen or felt has to be tried in the running program too. The `engine-mcp` tools start and control Debug and Release programs.
- After trying things in the editor, do not save the user's levels, and check that `git status` shows only what you meant to change.

## Git
- Commit only when asked. Do not push: the user does that. After a commit, end with the command to push it, ready to run from any folder. Give one for each repository with unpushed commits (the engine's and the game's), each in its own `powershell` block: `git -C <full path of the repository> push`.
- The title says what changed, with its area first: `Editor: fix a crash when the clipboard has no text`. The text below says why.
- Changes in the working tree that you did not make are the user's. Leave them out of your commit, and mention them.
- Source files have Windows line endings (CRLF). `sed -i` and `perl -i` in Git Bash can turn them into LF: run `unix2dos` on the file afterwards.
- This repository is public. No secrets, personal data or assets without a license. File size limits are in `README.md`.
