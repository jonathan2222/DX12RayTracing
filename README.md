# Runestone Engine

<img src="Assets/Editor/Logo.png" alt="The Runestone logo: a stone with a glowing rune" width="640">

A game engine for Windows, written in C++20 with DirectX 12. It has an editor, ray-traced shadows, physics, audio and game UI, and it packages finished games. It began as a sandbox project for me to learn about DirectX 12.

The `RS` prefix in the code stands for **R**une**s**tone.

This project is made using AI: much of the code is written with AI coding tools (Claude Code).

## Build
**Only supported Windows (as you might know) and Visual Studio 2019/2022**
1. Clone project
2. Run UpdateExternals.bat
3. Might need to go into Externals/ImGui and change to the "docking" branch if it is not already that.
4. This project uses the DirectX Shader Compiler thus would need the dxcompiler.lib, dxcompiler.dll and dxil.dll.
    To get the right one, you can go into **../Windows Kits/<os number, 10/11>/bin/<version>/x64** and copy the relavent files into **Externals/dxc/**.
5. Run the Premake script for your Visual Studio version (for example **Premake vs2026.bat**). Run it again after files are added or moved.

The paths to the engine's assets and to a game's project are compiled in, so run Premake and build again if the repository is moved.

## Games and the editor
**Editor** opens the engine's own assets. Each game has its own editor executable, such as **Game1Editor**, which knows the game's components and opens its project. A game consists of:
- **\<Game\>.rsproject**: name, module, asset folder, start level, icon and window (see `Projects/Engine/Src/Project/Project.h`). File > Project Settings in the editor changes it.
- **Module/**: a static library that registers the game's components and systems (`RS::GameModule`).
- **EditorMain/**: `main()` of the game's editor.
- **PlayerMain/**: `main()` of the game itself, such as **Game1**, which plays the start level without the editor.

`Projects/Games/Game1` is the example. Its premake script makes the projects with `GameModuleProject`, `EditorExecutable` and `GameExecutable`.
Use `-project <file>` to open another project file, and `-level <file>` to open another level.

**[Docs/MakingAGame.md](Docs/MakingAGame.md)** explains step by step how to make a game.

**A new game:** File > New Game in any editor copies `Tools/GameTemplate` to `Projects/Games/<Name>`, runs Premake and compiles the game's editor.

**A game in a repository of its own:** clone it into `Projects/Games/<Name>`, add that folder to `.gitignore` here, and run Premake. The build finds every game in `Projects/Games`. **PaperFront** is made that way, and its `EngineVersion.txt` has the engine commit it was made with.

**A game for players:** File > Build Game in the game's editor makes a folder in `Projects/Games/<Game>/Build` with everything the game needs (see `Projects/Engine/Src/Project/PackagedGame.h`). It runs on a Windows PC with a DirectX 12 GPU, without Visual Studio or this repository. Both need Visual Studio with C++ here.

**Before you release a game,** go through [Docs/ReleaseChecklist.md](Docs/ReleaseChecklist.md): the default font has to be replaced, and licenses added.

## File and repository size limits
The repository is on GitHub without Git LFS. Stay below these sizes (checked against GitHub's documentation in December 2026):

| What | Our limit | GitHub |
|---|---|---|
| One file | 50 MB | Warns above 50 MB, **blocks the push above 100 MB** |
| One push | 1 GB | **Blocks pushes above 2 GB** |
| Whole repository, with history | 1 GB | Recommends below 1 GB, strongly recommends below 5 GB, and 10 GB at most |

- Every committed version of a file stays in the history, also after the file is deleted. Commit textures and models when they are finished, not after every change.
- Use textures of 2048 x 2048 or smaller unless the detail is needed.
- Keep high-poly models and other large source files out of the repository.
- If the repository gets close to 1 GB, or a file has to be larger than 50 MB, move the large files to Git LFS first.

To see the size of the repository, run `git count-objects -vH` and add `size` and `size-pack`. To list files above 50 MB before a commit, run this in PowerShell:

```powershell
git ls-files -co --exclude-standard | Get-Item | Where-Object Length -gt 50MB
```

See GitHub's pages about [repository limits](https://docs.github.com/en/repositories/creating-and-managing-repositories/repository-limits) and [large files](https://docs.github.com/en/repositories/working-with-files/managing-large-files/about-large-files-on-github).
