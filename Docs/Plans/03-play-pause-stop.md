# Step 3: Play, Pause and Stop — Implementation Plan

Step 3 of the [game editor roadmap](../GameEditorPlan.md#3-play-pause-and-stop). Press Play in the editor, watch the level run, press Stop, and be exactly where you were.

**Done when:** after playing a level that moves, spawns and destroys entities, Stop gives back identical level JSON, the same file and unsaved state, and a working undo history.

## Scope

| In this step | Not in this step |
|---|---|
| Play, Pause, Step and Stop: buttons, shortcuts, remote commands | A Game view with the game's own camera (step 4) |
| Snapshot on Play, restore on Stop | Sending keys to the game while the editor has focus (step 4) |
| Undo history, saving, opening and closing while playing | Pausing and stopping sounds (step 12) |
| A failing system pauses the game | Recovering from crashes and asserts |

## What the code does today

| Area | Now | Why it matters |
|---|---|---|
| `SceneManager` | Starts and stops systems. A level requested during play becomes the active file. | Stop must bring back the level *and* its file. |
| `EditorHistory` | Finds steps by comparing the editor with the last step. | A running game would become undo steps. |
| Canvas | Frames the level when its generation changes. | It would jump on Stop, and whenever the game restarts a level. |
| Saving | `SaveActiveLevel` writes the active level. | It would write the running game into the level file. |
| Escape | `EngineLoop` closes the application. | A game that uses Escape would close the editor. |
| `Input` | Gets no keys while ImGui wants input, which in the editor is nearly always. | Until step 4 a game gets keys only while it has locked the mouse. |

## Decisions

**1. The snapshot is in `SceneManager`**, not in the editor. It can then be tested without the editor, and it protects the file from the remote commands too.

**2. Everything can be edited while playing, and nothing is kept.** The Hierarchy, Properties and gizmo work on the running level. Saving is refused.

**3. Opening, creating and closing stop the game first**, then ask about unsaved changes as usual.

**4. Stop always returns to the level that was open at Play**, whatever level the game has loaded since. The selection returns by position. The canvas keeps its view, unless the game had loaded another level.

**5. Starting the played level over uses the snapshot, not the file.** Unsaved changes would otherwise disappear the first time the player dies, and a level that was never saved could not be restarted.

**6. Undo and redo are off while playing.** What the user changed in the editor meanwhile, such as the camera or open windows, becomes part of the current step at Stop.

**7. While paused, only the systems that run while editing are updated**, so an entity moved with the gizmo is drawn where it is.

**8. A step is one fixed update and one update**, both with the fixed time step, so stepping gives the same result every time.

**9. An exception from a system is logged and pauses the game.** The level can be looked at, and stopped. Crashes and failed asserts are not caught.

**10. Pause and Stop give the mouse back.** Resume locks it again if the game had locked it. Escape stops the game instead of closing the editor, and is the way out when the game has the mouse.

**11. Sounds belong to the system that plays them**, which stops them in `OnStop`. Pausing every sound needs a better audio back end, so it comes with step 12.

## Design

### SceneManager

```cpp
void StartPlaying();		// Takes the snapshot.
void StopPlaying();			// Restores it.
bool IsPlaying() const;		// Also true while paused.
void SetPaused(bool paused);
bool IsPaused() const;
void Step(float fixedDeltaTime);	// Only while paused.
```

`SaveActiveLevel` fails while playing. `HasUnsavedChanges` answers for the level that Stop returns to. `RequestLevel` with the played level's path (empty if it was never saved) starts it over from the snapshot.

### Editor

| Action | Button | Shortcut | Remote command |
|---|---|---|---|
| Play, resume | Play | F5 | `editor.play` |
| Pause, resume | Pause | F6 | `editor.pause` (`paused`, default true) |
| Step one frame (pauses first) | Step | F7 | `editor.step` (`frames`, default 1) |
| Stop | Stop | Shift+F5, Escape | `editor.stop` |
| Read the state | | | `editor.play_state` |

Every remote command answers with `state` (`editing`, `playing` or `paused`), the active level and its file. `editor.step` answers when the frames have run. EngineMCP needs no change: it lists the application's commands.

The buttons are in the middle of the menu bar. While the game runs, the menu bar is orange and the canvas has an orange border. While paused, both are blue.

`EditorHistory::BeginPlay` takes a step of any change that is not in one yet. `EndPlay` restores the selection and, if needed, the views from that step, and takes over the live state.

## Work order

- [x] Snapshot, pause, step and failing systems in `SceneManager`.
- [x] The history, the canvas and level files while playing.
- [x] Buttons, shortcuts, mouse and Escape.
- [x] Remote commands, `Docs/EngineMCP.md`.
- [x] Tests, and Status and Progress in the roadmap.

## Tests

In `LevelRuntimeTests.cpp`:

| Test | Checks |
|---|---|
| Stop restores | After moving, spawning and destroying: identical JSON, same file and saved state, with and without unsaved changes, and after the game loaded another level. |
| Saving | Refused while playing, and the file is untouched. |
| Pause and step | Nothing runs while paused except editing systems. A step is one fixed update and one update. |
| Starting over | From the snapshot, for saved, unsaved and never saved levels. |
| A failing system | Logged, paused, and Stop still restores. |

By hand with EngineMCP, using a temporary system in Game1's module: play, step, pause, edit while paused, stop, then undo and redo steps from before Play. The view and the selection stay. Saving is refused.

## For later steps

- **Step 4** routes the keys to the Game view and decides whether Escape still stops the game. (It does not: Escape gives the input back to the editor.)
- **Step 5** decides what the standalone game does when a system fails: a paused game without an editor looks frozen.
- **Step 7** gives entities stable ids, so the selection no longer has to be found by position.
- **Step 12** pauses and stops sounds.
