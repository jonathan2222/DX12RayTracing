# Step 4: Camera component and Game view — Implementation Plan

Step 4 of the [game editor roadmap](../GameEditorPlan.md#4-camera-component-and-game-view). The level decides what the player sees.

**Done when:** the Game view shows the level through its camera while the Canvas shows it freely, in 2D and 3D levels, and typing in the editor does not move the player.

## Scope

| In this step | Not in this step |
|---|---|
| `CameraComponent`, choosing the active camera | Several cameras on screen at once, camera effects |
| `SceneRenderer`, used by the Canvas and the Game view | The player using it (step 5) |
| Game window with aspect ratios | Fixed resolutions, playing in a separate window |
| Camera icons, frustums, "align camera to view" | A camera preview in the Canvas |
| Who gets the keyboard and mouse | Input actions and gamepads |

## Decisions

**1. One `SceneRenderer` draws every view of a frame together.** The mesh instances, the bottom level structures and the TLAS do not depend on the camera, so they are made once per frame. Only the culling, its draw arguments and the drawing are done per view. `MeshRenderer::Extract` therefore takes a list of views.

**2. A camera looks along its entity's -Z, with +Y up.** The entity's position and rotation place it, also through its parents. Its scale is ignored.

**3. The active camera is the one with the highest `Priority` among those with `Active` on.** With equal priorities the first in draw order wins, so the choice survives saving and Stop. Hidden layers do not matter: hiding a layer is for its visuals.

**4. A level without a camera shows black.** The Game view says so and offers to add one. No default camera is invented, since a game would then look different when a camera is added.

**5. The level's kind decides sprite order and depth testing, not the camera.** A 2D level uses draw order without depth. A 3D level sorts back to front with a depth test. The Canvas still follows its own 2D/3D view.

**6. An orthographic camera in a 2D level has no near and far plane.** Depth means nothing there, and a camera at Z = 0, such as a child of the player, would otherwise see no sprites. A camera added in the editor is orthographic in a 2D level and perspective in a 3D level.

**7. The game has the input, or the editor has it, never both.** `Input::SetRoute` has three values:

| Route | When | Who gets keys, buttons and wheel |
|---|---|---|
| `Automatic` | Not playing, and every program without an editor | The game, unless ImGui wants them (as before) |
| `Game` | Playing, and the Game view has the input | The game, except mouse presses outside the picture |
| `UI` | Playing otherwise | Only ImGui. The game's cursor stands still. |

**8. Play gives the game the input** and shows the Game view, if it is open and the level has a camera. A click on the picture does it too. **Escape gives it back**, and the game keeps running. So does focusing another window, Pause and Stop. The game also sees the Escape press.

Escape no longer stops the game, as it did in step 3: Stop is Shift+F5. F5, F6 and F7 work while the game has the input, also with a locked mouse. The editor's other shortcuts do not.

**9. The mouse can be locked only while the game has the input.** It is locked again when the game gets the input back.

**10. The game asks for the mouse position in its picture** with `Input::GetMousePosInView`, 0 to 1 from the top left. `GetMousePos` is in window pixels, which mean nothing inside the editor.

## Design

### Engine

| File | What |
|---|---|
| `Scene/Components.h` | `CameraComponent`: active, priority, orthographic, field of view, orthographic size (world units from bottom to top), near, far, clear color |
| `Scene/Camera.h` | `SceneView` (matrices, position, direction, clear color, 2D or 3D), `FindActiveCamera`, `MakeCameraView`, `MakeDefaultCamera` |
| `Scene/SceneRenderer.h` | `SceneRenderer::Render(graph, level, targets)`: a pass per target |
| `Scene/MeshRenderer.h` | `Extract` for several views |
| `Core/Input.h` | `SetRoute`, `SetView`, `GetMousePosInView` |

### Editor

- `Editor` owns the `SceneRenderer`. After the windows are drawn, it collects the views of the visible windows and draws them.
- `GameView` ("Game") is a tab next to the Canvas. Its toolbar has the aspect ratio (Free, 16:9, 16:10, 21:9, 4:3, 9:16), which is remembered per project.
- The Canvas draws a camera icon, the frustum of a selected camera, and a faint frustum of the active one. "Align Camera to View" is in its context menu. The Hierarchy, the Canvas and the Game view can add a camera, which starts with what the Canvas shows.
- Remote commands: `editor.game_view` (state, aspect ratio, input) and `editor.align_camera`.

## Work order

- [x] `CameraComponent`, `Camera.h` and tests.
- [x] Several views in `MeshRenderer`, `SceneRenderer`, the Canvas moved to it, and tests.
- [x] Input routes and tests.
- [x] The Game window, and who has the input.
- [x] Icons, frustums, adding and aligning cameras.
- [x] Remote commands, `Docs/EngineMCP.md`, Status and Progress in the roadmap.

## Tests

| Test | Checks |
|---|---|
| Camera choice | Priority, inactive cameras, equal priorities, no camera |
| Camera views | What is in the middle and at the edges, near and far, parents and scale, 2D levels |
| Two views at once | Each target shows its own camera, and the ray tracing structure is shared |
| Input routes | Held keys are released, the cursor does not jump, presses outside the picture, the position in the picture |

By hand: 2D and 3D levels in both windows, and with a temporary system in Game1's module: typing in the editor while playing, Escape, clicking back, a locked mouse.

## For later steps

- **Step 5** uses `SceneRenderer` and `MakeCameraView` in the player.
- **Step 6** may want a helper from the mouse position to a point in the level.
