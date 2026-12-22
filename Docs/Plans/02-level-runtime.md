# Step 2: Level runtime — Implementation Plan

Step 2 of the [game editor roadmap](../GameEditorPlan.md#2-level-runtime). It gives every level the right systems, and lets gameplay code change the level safely while it runs.

**Done when:** tests show that a loaded level runs module systems in order, that fixed updates are independent of frame rate, and that entities can be spawned and destroyed from inside a system.

## Scope

| In this step | Not in this step |
|---|---|
| Systems registered by the engine and the module, and given to every level | Play, Pause and Stop in the editor (step 3) |
| Phases, fixed updates, start and stop callbacks | Interpolating visuals between fixed updates (see [Decisions](#decisions)) |
| Deferred creating, destroying, adding and removing | Running systems in parallel |
| Asking for another level from game code | Loading levels in the background |
| Game state outside entities | Saving that state |
| The editor calls the fixed update | Correct key presses in fixed updates (step 9) |

The editor still never plays, so nothing changes for its users.

## What the code does today

| Area | Now | Why it matters |
|---|---|---|
| Systems | `Level`'s constructor adds the `TransformSystem`. | New, loaded and restored levels all go through this constructor, so it is the one place to add the others. |
| Changes during an update | `Registry::Each` hands out references into the pools it iterates. Creating or destroying entities moves them. | A system cannot spawn or destroy from its loop. |
| `Registry::Create` | Touches no pool. | A handle can be given out at once, and its components added later. |
| Replacing the level | `SceneManager` destroys the old level right away. | From inside a system, that destroys the running system. |
| Fixed tick | `FrameTimer` makes at most 3 calls per frame and keeps the rest of the time for later. | After a hitch, such as loading a level, the game runs up to three times too fast until it has caught up. |
| `Editor::Update` | Drops stale selections, then updates the level. | A level replaced by the update would be drawn with the old selection. |

## Decisions

**1. The order within a frame**

1. Input.
2. Fixed updates, zero or more. Each one runs every phase.
3. The update. It runs every phase once.
4. A requested level is loaded.
5. Rendering reads the world transforms.

**2. Systems state their order with a phase**, and run in registration order within it. The engine's systems are registered before the module's. Explicit before/after rules need sorting and cycle checks, and nothing needs them yet.

| Phase | For |
|---|---|
| `Early` | Reading input, timers |
| `Default` | Game logic, physics |
| `Transform` | The `TransformSystem` |
| `Late` | What needs final world transforms: cameras that follow, attached visuals |

**3. Deferred changes are applied after every phase.** What `Default` spawns has a world transform, and is seen by `Late`, in the same update.

**4. World transforms are also updated in each fixed update**, so the second fixed update of a frame does not see the positions from before the first.

**5. Visuals are not interpolated yet.** Objects moved in a fixed update move 60 times per second, which can look uneven on faster displays. When a game needs it (step 6 or 10), an opt-in component that is not saved holds the previous world matrix, and the renderers blend. `WorldTransformComponent` stays the exact state, so game rules never read a blended value.

**6. Systems are new for each level.** Their members reset when the level is loaded, restored or requested again. What must outlive a level goes in the game state.

**7. When the fixed update cannot keep up, the game slows down.** Time beyond the limit per frame is dropped.

## Design

### Systems

```cpp
// ECS/System.h
enum class SystemPhase : uint8 { Early, Default, Transform, Late, Count };

class System
{
	virtual const char* GetName() const = 0;
	virtual SystemPhase GetPhase() const { return SystemPhase::Default; }
	virtual void OnStart(const SystemContext& context) {}		// Play starts, or the level is entered while playing.
	virtual void OnStop(const SystemContext& context) {}		// Play stops, or the level is left. Reverse order.
	virtual void FixedUpdate(const SystemContext& context) {}	// Only while playing.
	virtual void Update(const SystemContext& context) {}
	virtual bool RunsWhileEditing() const { return false; }		// Update only.
};
```

`SystemContext` gets a `Level* pLevel`, null when a scheduler is used without a level.

```cpp
// Scene/SystemRegistry.h
SystemRegistry::Register<EnemySystem>();	// In GameModule::RegisterSystems.
```

`Level`'s constructor asks the registry for one of each. Registering a type twice does nothing. The engine's own systems are always there, so a `Level` made without `SceneManager::Init` works as before. `SceneManager::Release` forgets the module's systems.

`GameModule::RegisterSystems` has an empty default, since a game may have none.

### Deferred changes

```cpp
// Scene/LevelCommands.h, from Level::GetCommands()
ECS::Entity CreateEntity(const std::string& name, LayerId layer, ECS::Entity parent = ECS::NullEntity);
void DestroyEntity(ECS::Entity entity);
template<typename T> void Add(ECS::Entity entity, T component = {});
template<typename T> void Remove(ECS::Entity entity);
void Defer(std::function<void(Level&)> change);		// Anything else, such as SetParent.
```

- `CreateEntity` returns the real handle at once, so components can be added to it and it can be stored. It becomes part of the level when the changes are applied.
- Changes are applied in the order they were made.
- A change to an entity that is gone by then is skipped silently: two bullets may hit the same enemy.
- An entity whose parent is gone is not created, and its handle becomes invalid.
- Changes made while changes are applied wait for the next time, so they cannot loop forever.
- Not thread safe, like the registry.

### Playing

`Level` gets `Start`, `Stop`, `IsPlaying`, `FixedUpdate(dt)` and `Update(dt)`. The `isPlaying` argument goes away: the level knows.

`SceneManager` gets `StartPlaying`, `StopPlaying` and `IsPlaying`. Whatever replaces the level while playing stops the old one, and the new one starts before its first update. Replacing the level from inside a system is refused: `LoadLevel` fails with an error, and the others assert.

### Asking for a level

`SceneManager::RequestLevel(path)`. The last request wins and is loaded at the end of `Update`. If loading fails, the error is logged and the current level goes on. Requesting the current level restarts it. `StopPlaying` drops the request.

### Game state

```cpp
// Scene/GameState.h, from SceneManager::GetGameState()
struct Score { int32 points = 0; };
SceneManager::Get()->GetGameState().Get<Score>().points += 10;
```

One value per type, made with its defaults on first use. It survives a change of level, and is cleared when play starts and when it stops.

### Fixed time step

The accumulator moves from `FrameTimer` to `Core/FixedTimestep.h`, which has no clock and can be tested. `EngineLoop::GetFixedDeltaTime` gives the step to the application.

## Work order

- [x] Phases, callbacks and `SystemRegistry`; `GameModule::RegisterSystems`.
- [x] `LevelCommands`.
- [x] Playing, level requests and `GameState` in `Level` and `SceneManager`.
- [x] `FixedTimestep`, and the editor calling the fixed update.
- [x] Tests, and Status and Progress in the roadmap.

## Tests

In a new `LevelRuntimeTests.cpp`:

| Test | Checks |
|---|---|
| Module systems | New, loaded and restored levels have them once each, in phase order. They are gone after `Release`. |
| Start and stop | Order, reverse order, once each. No fixed update and no game system while editing. |
| Fixed time step | The same number of steps at 24, 60 and 144 frames per second. Time is dropped after a hitch. |
| Spawning and destroying | From inside `Each` over the same components, with parents, twice destroyed, and gone parents. |
| World transforms | Right for `Late` systems, for spawned entities, and in a second fixed update. |
| Level requests | Loaded after the update, last one wins, a failed one keeps the level, `LoadLevel` refused inside a system. |
| Game state | Kept between levels, cleared by start and stop. |

By hand: `Editor` and `Game1Editor` open, edit and undo as before. Sandbox and Game1 run with `-quitAfterFrames 200`. All three configurations build.

## For later steps

- **Step 3** calls `StartPlaying` and `StopPlaying`, takes the snapshot and adds pausing. The transforms must still be updated while paused. A level requested during play becomes the active file, which Stop must undo.
- **Step 6** adds Game1's first systems.
- **Step 9** decides how a fixed update sees key presses.
