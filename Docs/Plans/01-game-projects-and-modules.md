# Step 1: Game projects and modules — Implementation Plan

Step 1 of the [game editor roadmap](../GameEditorPlan.md#1-game-projects-and-modules). It lets the editor open a game: its assets, its levels and its own component types.

**Done when:** a component defined in Game1's module can be added in the editor, is saved, and loads again, with no Game1-specific code in the engine or the editor. Opening that level in an editor without the module, changing something and saving it loses nothing.

## Scope

| In this step | Not in this step |
|---|---|
| Game modules that register components | Systems (step 2 adds them to the same interface) |
| A project file: name, module, assets, start level | Editing it in the editor, creating projects, packaging (step 16) |
| An editor executable per game | Opening another project without restarting |
| Paths that do not depend on the working directory | A shared game application (step 5) |
| Unknown components and fields kept through load, undo and save | Renaming or converting old components |
| Game1 gets a module, a project file and an editor | Changes to Game1's current gameplay code (step 6) |

The roadmap says a module registers components *and systems*. Here it registers only components: nothing runs systems yet, and step 2 decides their order and lifetime.

## What the code does today

| Area | Now | Why it matters |
|---|---|---|
| Editor build | One executable, `Projects/Editor`. Startup is in `main()`. | It must be reusable by an editor for each game. |
| Paths | `RS::Engine` holds four folders, relative to the working directory by default. The editor uses `../../Assets/` for both its own and the engine's assets. | Only works when started from the project folder. |
| Engine shaders | Every engine and editor shader is loaded with `isInternalPath = true`. | Good: pointing the application folder at a game does not break them. |
| Textures, meshes | Looked up in the application's folder, then the engine's. | Already right for games. |
| Startup order | `Logger::Init`, `LaunchArguments::Init`, `Config::Init`, then the window and the device. | `-project` is known before the config is read, but after the log file is opened. |
| Editor state | `Documents/RSDefault/PersistentData.cfg` (last level, recent levels, open windows). `imgui.ini` goes in the working directory. | Shared by every editor, so two games would overwrite each other's. |
| Unknown data | `LevelSerializer` skips unknown components and fields with a warning. Undo restores levels through the same code. | **They are lost on the next undo or save.** |
| Name clashes | `ComponentReflection::Register` replaces an existing component that has the same name. | A game registering "Mesh" would silently replace the engine's. |
| EngineMCP | `engine_launch` needs a folder called `Projects/<app>` or `Projects/Games/<app>`. | It would refuse to start `Game1Editor`. |

## Decisions

**1. One editor executable per game (`Game1Editor`).** The plain `Editor` stays, without a module.
A single editor linking every game would mix their component names, and one game that fails to compile would block all the others. The cost is one more executable per game to link.

**2. The module is passed to the editor in code.** `Game1Editor`'s `main` calls `Game1::GetModule()`. The linker therefore keeps the module's code, with no static initializers needed.

**3. Development builds know their paths at compile time.** Premake defines `RS_ENGINE_ROOT` and `RS_DEFAULT_PROJECT` as absolute paths, as the unit tests already do for their assets. `-project <file>` overrides the project. Step 16 replaces this for packaged games.

**4. Unknown data is kept on the entity**, in a hidden component. Duplicate, delete and undo then handle it with little extra code.

**5. The project file is JSON**, like levels.

**6. A project for another module is refused at startup**, with a message that names the module it needs. Continuing would show a game with all of its components missing.

## Design

### Files and projects

```
Projects/
  Editor/
    premake5.lua            EditorLib (static library) and Editor (executable)
    Src/                    EditorLib: everything there now, plus EditorApp.h/.cpp
    Main/EditorMain.cpp     Editor: main() without a module
  Engine/Src/Project/
    GameModule.h            The interface a game implements
    Project.h/.cpp          Reads a project file and sets the paths
  Games/Game1/
    premake5.lua            Game1 (as now), Game1Module and Game1Editor
    Game1.rsproject
    Assets/Levels/Main.level.json
    Module/                 Game1Module: Game1Module.h/.cpp, Components.h
    EditorMain/EditorMain.cpp
    Src/                    The current game, unchanged
```

The current `Game1` executable does not link the module yet. It has its own global `Entity` class and is replaced in step 6. All module code goes in `namespace Game1` so names cannot collide later.

### Module interface

```cpp
// Engine/Src/Project/GameModule.h
namespace RS
{
	// A game's code, as the editor and the game's executable see it.
	class GameModule
	{
	public:
		virtual ~GameModule() = default;

		// Matches "module" in the project file.
		virtual const char* GetName() const = 0;
		// Describes the game's components (ComponentReflection::Register). Called once, after the built-in ones.
		virtual void RegisterComponents() = 0;
	};
}
```

```cpp
// Games/Game1/Module/Components.h
namespace Game1
{
	struct PlayerComponent
	{
		float speed = 10.f;		// World units per second.
		int32 maxHealth = 100;
	};

	RS::GameModule& GetModule();	// In Game1Module.h/.cpp.
}
```

`SceneManager::Init` takes the module as an optional pointer (default null) and calls `RegisterComponents` after `ComponentReflection::RegisterBuiltIns`. This is before the editor loads its first level. Unit tests that call `Init()` are unaffected.

**Name clashes:** `ComponentReflection::Register` logs an error and keeps the first component when the name belongs to another type, or the type already has another name. The builder it returns then describes a discarded `ComponentInfo`, so the calling code needs no check. Registering the same type under the same name again still works, since tests do that.

### Project file

```json
{
	"format": "RSProject",
	"version": 1,
	"name": "Game1",
	"module": "Game1",
	"assets": "Assets",
	"startLevel": "Main.level.json"
}
```

| Field | Meaning | If missing |
|---|---|---|
| `format`, `version` | As in level files. A newer version is refused. | Refused |
| `name` | Shown in the editor. | The file's name |
| `module` | Must equal the linked module's `GetName()`. | No module needed |
| `assets` | Folder, relative to the project file. | `Assets` |
| `startLevel` | In the `Levels` folder of the assets. | None |

Unknown fields are ignored, so later steps can add settings. Nothing writes the file in this step.

```cpp
// Engine/Src/Project/Project.h
namespace RS
{
	struct Project
	{
		std::string name;
		std::string module;
		std::string filePath;		// Absolute, with forward slashes, like the folders below.
		std::string rootFolder;		// Folders end with '/'.
		std::string assetFolder;
		std::string startLevel;

		// Empty, with the reason in 'pError', if the file cannot be used.
		static std::optional<Project> Load(const std::string& path, std::string* pError = nullptr);

		// Points RS::Engine's asset and temporary folders at the project.
		void Apply() const;
	};
}
```

### Paths

| Folder in `RS::Engine` | Without a project | With a project |
|---|---|---|
| Internal data (engine assets) | `<root>/Assets/` | `<root>/Assets/` |
| Data (application assets) | `<root>/Assets/`, as today | `<project>/Assets/` |
| Debug (logs) | `<root>/Debug/` | `<root>/Debug/`, since the log opens before the project is known |
| Temp (config, profiles) | `<root>/Debug/Tmp/` | `<project>/Debug/Tmp/` |

`<root>` is `RS_ENGINE_ROOT`. Log files already carry the executable's name, so sharing their folder is fine. `Debug/Tmp` is already ignored by git at any depth.

Editor state moves with the project:

- `PersistentData.cfg` and `imgui.ini` go in `<project>/Debug/Tmp/Editor/`. The folder must exist before ImGui saves.
- `io.IniFilename` keeps only a pointer, so the string must live as long as the ImGui context. Set it after `ImGuiRenderer::Init` and before the first frame, because `Editor::SaveSelectedDockTabs` reads what the file loaded.
- Without a project, both stay where they are today, so your current layout and recent levels are kept.

Only the editors change. Sandbox and the current Game1 keep setting their own relative paths.

`EditorMain.cpp` also has a leftover VMap test that writes `./Assets/Config/PersistentData.cfg` on every start. Remove it: it would create an `Assets` folder wherever the editor is started from.

### Editor startup

`main()` becomes a function in `EditorLib`:

```cpp
// Editor/Src/EditorApp.h
namespace RSE
{
	struct EditorAppDesc
	{
		RS::GameModule* pModule = nullptr;	// Null: only the engine's components.
		std::string defaultProject;			// Used without -project. Empty: no project.
	};
	int RunEditor(int argc, char* argv[], const EditorAppDesc& desc);
}

// Games/Game1/EditorMain/EditorMain.cpp
int main(int argc, char* argv[])
{
	return RSE::RunEditor(argc, argv, { .pModule = &Game1::GetModule(), .defaultProject = RS_DEFAULT_PROJECT });
}
```

Order inside `RunEditor`:

1. Set the engine folders from `RS_ENGINE_ROOT`.
2. `Logger::Init`, then `LaunchArguments::Init`.
3. Load the project from `-project` or `defaultProject`, check its module, and `Apply` it.
4. `Config::Init`, which now reads the project's config.
5. The window, input, device and editor, as today. `Editor::Init` gets the module and passes it to `SceneManager::Init`.

If step 3 fails, log the reason, show a message box and exit with an error code. There is no window yet, so a toast is not possible. Skip the message box when `-quitAfterFrames` is given, so automated runs do not hang.

`Editor::Init` opens the last level, else the project's `startLevel`, else a new level. The window title is `<project name> - Editor`. It must be set directly, because the title is otherwise read back from the saved config.

The menu bar shows the project's name, and `engine.info` reports the project's name and file (null without one).

### Keeping unknown data

```cpp
// Engine/Src/Scene/UnknownData.h
namespace RS
{
	// What a level file had for an entity that this build does not know. Not reflected: only LevelSerializer, the
	// Properties panel and the remote commands look at it.
	struct UnknownDataComponent
	{
		nlohmann::json components;	// Component name -> its JSON, whole.
		nlohmann::json fields;		// Known component name -> { unknown field name -> value }.
	};
}
```

| Case | Behavior |
|---|---|
| Unknown component | Its JSON is stored whole, whatever its type, and written back unchanged. |
| Unknown field of a known component | Stored under `fields`, and written back while the entity still has that component. |
| Known field with a value that does not fit | As today: a warning, and the default is used. The old value is **not** kept, because it would undo later edits to that field. |
| Component removed in the editor | Its stored unknown fields are removed too, so they do not return if it is added again. |
| Duplicate, delete | Nothing to add: `CopyComponents` and `Destroy` cover every component type. |
| Undo, redo | Nothing to add: steps are level JSON, which now includes the unknown data. |
| The module is available again | The file looks as if it had never been opened without it, so it loads normally. |

A known component always wins over stored data with the same name. JSON object keys are sorted, so saving stays deterministic and the unsaved changes check keeps working.

Removal happens in two places today: Properties and `scene.remove_component`. Put it in one function that both call, `UnknownData::RemoveComponent(registry, entity, info)`.

**Properties** lists unknown components last, greyed out, with the text "Not known to this editor. Kept when saving." and a Remove button.

**Remote commands:** `EntityToJson` in `SceneRemote.cpp` adds `unknownComponents` (names only) when there are any. `scene.remove_component` accepts those names.

**Warnings:** each skipped item becomes a toast today. A level with 200 enemies and no module would show 200. `SceneManager::LoadLevel` should log one warning per component name, with a count. `LevelLoadResult::warnings` keeps the full list, with "kept" instead of "skipped".

### Build

- `EngineLinks()` stays only in `Engine`, which merges the external libraries into `Engine.lib`. **The new static libraries must use `EngineIncludes()` and not link `Engine`**, or its contents could be merged twice. Only executables call `UseEngine()`.
- `UseEngine()` adds the `RS_ENGINE_ROOT` define.
- `ImGuizmo` is compiled only in `EditorLib`.
- New helpers in `premake5-helper.lua`: `EditorExecutable(name, files, links)`, used by both `Editor` and the games, and `GameModuleProject(name)` for the static library.
- Remove the `RS_LOG_FILE_PATH` and `RS_ASSETS_PATH` defines from Game1's script. Nothing uses them.
- Moving files needs a new run of `Premake vs2026.bat`.

`EditorLib` and `Editor` share a folder, as do Game1's three projects. That works because their project files and `obj` folders are named after the project.

### EngineMCP

- `engine_launch` accepts any built executable. It starts in `Projects/<app>`, else `Projects/Games/<app>`, else, for `<game>Editor`, `Projects/Games/<game>`. If there is no such folder, it uses the repository root instead of failing.
- Update the tool description and `Docs/EngineMCP.md`: `Game1Editor`, `-project`, and the new field in `engine_info`.

## Work order

Each part builds, passes the tests and can be committed on its own.

### 1. Keep unknown data

First, because it protects levels as soon as there are game components.

- [ ] `UnknownDataComponent`, and reading and writing it in `LevelSerializer`.
- [ ] Shared component removal, used by Properties and `scene.remove_component`.
- [ ] Unknown components shown in Properties and in the remote commands.
- [ ] One log warning per component name when loading.
- [ ] The comment in `LevelSerializer.h` that says unknown data is skipped.

### 2. Project file and paths

- [ ] `Project::Load` and `Project::Apply`.
- [ ] The `project` launch parameter. Add it at the end of `LaunchParams.h`: ids come from line numbers.
- [ ] `RS_ENGINE_ROOT`, and the editor's folders set from it.
- [ ] `PersistentData.cfg` and `imgui.ini` in the project.
- [ ] The VMap test removed from `EditorMain.cpp`.

### 3. Split the editor

- [ ] `EditorLib`, `RunEditor`, and the small `Editor` executable. No change in behavior.
- [ ] `EditorExecutable` in the premake helpers.

### 4. Modules and Game1

- [ ] `GameModule`, and `SceneManager::Init` and `Editor::Init` taking one.
- [ ] Name clash check in `ComponentReflection`.
- [ ] `Game1Module` with `PlayerComponent`, `Game1.rsproject`, `Game1Editor`.
- [ ] Module check, start level, window title and project name in the menu bar.
- [ ] `Main.level.json`, made in `Game1Editor`: a 2D level with a player sprite that has a `PlayerComponent`.

### 5. Tools and docs

- [ ] `engine_launch` and `engine.info`.
- [ ] `Docs/EngineMCP.md`, and the README's build section.
- [ ] Status and Progress in the roadmap.

## Tests

New unit tests, in `SceneTests.cpp` and a new `ProjectTests.cpp`:

| Test | Checks |
|---|---|
| Unknown component round trip | Load, save: identical JSON, for a root, a child and a component that is not an object. |
| Unknown field round trip | Kept next to edited known fields. Gone after its component is removed and added again. |
| Unknown data and editing | A duplicate has its own copy. `SceneManager::RestoreLevel` keeps it. |
| Loading alone changes nothing | `HasUnsavedChanges()` is false after opening a level with unknown data. |
| Module registration | A test module's component is saved and loaded, and appears in `scene.component_types`. |
| Name clash | Registering another type as "Mesh" logs an error and leaves the engine's component working. |
| Project file | Valid, missing, not JSON, wrong format, newer version, defaults, an `assets` path with `..`. |
| Project paths | After `Apply`, the levels folder is in the project. The test restores `RS::Engine`'s folders. |

The existing "Level save and load" test expects three warnings for unknown and unfitting data. That count stays; extend it to check that the unknown data is saved again.

By hand, or with EngineMCP:

1. `Editor` starts as before, with the same layout, recent levels and last level.
2. `Game1Editor` opens `Main.level.json`. **Player** is in Add Component, and its fields can be edited, undone, saved and reloaded.
3. Start `Game1Editor` from another working directory: same result, and no stray files there.
4. Open Game1's level file in the plain `Editor`. One warning, and Player is shown as unknown. Move the entity, undo, move it again and save. In `Game1Editor`, the Player component still has its values.
5. Start `Editor -project <path to Game1.rsproject>`: a clear message naming the module `Game1`, then it exits.
6. Sandbox and the current Game1 still run with `-quitAfterFrames 200`.
7. All three configurations build.

## Risks

| Risk | What to do |
|---|---|
| Duplicate symbols or odd static library merging after the editor split | Do part 3 alone, and check Debug, Release and Production before going on. |
| Code that assumes a relative asset path | `LevelSerializer::ResolvePath` compares against the asset folder's text. Always use absolute paths with forward slashes, and test it with both kinds. |
| Absolute paths compiled into the executable | Moving the repository needs a rebuild. Acceptable in development, and step 16 removes it. |
| Building both the game and its editor takes longer | Game code is compiled once, in the module. Only linking is repeated. |

## For later steps

- **Step 2** adds system registration to `GameModule`.
- **Step 5** has the game's executable load the same project file and link the module.
- **Step 7** may change field types. Unknown fields are then already safe, but a field whose *type* changed still falls back to its default. Level versions or conversions are decided there.
- **Step 16** writes the project file, creates projects from a template and replaces the compile-time paths.
