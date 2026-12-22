# Step 6: A slice of Game1 — Implementation Plan

Step 6 of the [game editor roadmap](../GameEditorPlan.md#6-milestone-a-slice-of-game1). Game1's core, made with the editor.

**Done when:** the slice is playable in the editor and as an executable, and the problems found are written down in the roadmap and reflected in its steps.

## Scope

| In this step | Not in this step |
|---|---|
| The rules of the old Game1 as components and systems in `Game1Module` | Menus, more enemies, balancing (step 17) |
| `Main.level.json` as the game's level | Enemies as prefabs (step 8) |
| Game over and starting again | Removing the old `Game1` (step 17) |
| Text and the mouse position for game code | Game UI (step 13), input actions (step 9), audio components (step 12) |

"As good as the old one" means the same rules, numbers, look and sounds. What the old game had and this one must have:

- The player is a hollow square that follows the mouse. Every 1.5 s it attacks for 0.4 s: it stands still, is not drawn, and hits everything it touches once, for 50.
- A new enemy every second from outside the picture, flying past the middle. 60% are squares (attack 10, 5 bits), the rest circles (attack 20, 10 bits). Both have 100 health.
- An enemy that is hit hurts the player by its attack. A dead one leaves bits, which slow down and can be picked up once slow.
- What the player touches turns yellow. Kills, health and bits are shown at the top left. Music, and a click for each attack.

**Changed on purpose**
- At 0 health the game is over, and Space starts it again. The old one went on with negative health.
- Kills count enemies only. The old one also counted every bit picked up.
- Everything that has left the area is removed. The old one kept what left it straight to the side or straight up.
- The text is a lighter blue: the old one is hard to read on black.

## Decisions

**1. The look comes from textures, not shaders.** `Circle.png` and `Frame.png` are white with alpha, and the sprite's color tints them. Shapes can then be used in any level and seen in the Canvas.

**2. Units are the editor's.** A 2D camera is 1080 high and a sprite is 100 wide by default. The old game was 20 units high, so its lengths and speeds are multiplied by 54.

**3. Rules run in the fixed update, movement in the per-frame update.** Spawning, touching, attacks and pickups are rules. Things move in straight lines, which gives the same result at any frame rate, and moving them per frame keeps them smooth on fast displays without interpolation. Physics (step 10) will need interpolation.

**4. Enemies are made in code.** Their size, color and numbers are a table in the module until prefabs exist. The spawner's own settings are in its component. An enemy can also be placed in the level by hand, with the same components.

**5. Game code writes text with `GameText`**, once per frame, and only the game's picture shows it: the Game view and the player, not the Canvas. Positions are parts of the picture and sizes are for a picture 1080 high, so it looks the same in every size. It stays while the game is paused. Step 13 replaces it with entities.

**6. The game asks where the mouse is in the level** with `GetMousePosInLevel`. A system does not know the camera's aspect ratio, so the engine does this.

**7. Sounds are loaded once per run of the program** and started and stopped with the level. A system that also runs while editing sees that the game is paused and pauses the music.

**8. The old `Game1` stays, and so does the name `Game1Player`.** Step 17 removes the one and renames the other, as the roadmap says.

## Design

### Engine

| File | What |
|---|---|
| `Scene/GameText.h` | `GameText::Draw(text, style)`, owned by `SceneManager` and cleared before each update of a running game |
| `Scene/SceneRenderer.h` | `SceneTarget::pText` |
| `Graphics/TextRenderer.h` | `MeasureText`, positions that are not whole pixels. `RunGame` and `RunEditor` start it. |
| `Scene/Camera.h` | `ViewPointToPlane`, `GetMousePosInLevel` |
| `Core/Input.h` | `GetViewSize` |
| `Audio/Sound.cpp` | Stop rewinds a paused sound. A sound's thread ends before what it uses is deleted. |

### Game1Module

| Component | Fields |
|---|---|
| `Player` | Attack Interval, Attack Duration, Attack Damage |
| `Health` | Health |
| `Enemy` | Attack, Bits |
| `Bit` | Pickup Speed |
| `Velocity` | Velocity, Friction |
| `Enemy Spawner` | Interval, Distance, Aim Radius, Speed, Circle Chance |

| System | When | What |
|---|---|---|
| Player | Update, early | Follows the mouse |
| Movement | Update | Velocity, friction, the size of bits |
| Spawner | Fixed update | New enemies, and removing what has left |
| Combat | Fixed update | Touching, attacks, damage, bits |
| HUD | Update, late | Text, game over, starting again |
| Sound | Update, also while paused | Music |

The score is in `GameState`. The level has two layers: "Enemies" with the spawner, and "Player" on top with the player and the camera.

## Tests

| Test | Checks |
|---|---|
| Mouse to level | 2D and 3D views, the middle and the corners, a camera that looks away |
| Game text | Cleared for each update, kept while paused, gone after Stop |
| Text in the picture | Only the target that asks for it |
| Game1 | Spawning, following the mouse, attacks, damage, bits, removal, game over and starting again |

By hand: the slice in the Game view and in `Game1Player`, next to the old game.
