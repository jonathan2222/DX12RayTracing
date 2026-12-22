# Sandbox Project for DirectX12

This is a sandbox project for me to learn about DirectX 12.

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
- **\<Game\>.rsproject**: name, module, asset folder and start level (see `Projects/Engine/Src/Project/Project.h`).
- **Module/**: a static library that registers the game's components and systems (`RS::GameModule`).
- **EditorMain/**: `main()` of the game's editor.
- **PlayerMain/**: `main()` of the game itself, such as **Game1Player**, which plays the start level without the editor.

`Projects/Games/Game1` is the example. Its premake script makes the projects with `GameModuleProject`, `EditorExecutable` and `GameExecutable`.
Use `-project <file>` to open another project file, and `-level <file>` to open another level.
