# Step 9: Input actions and gamepad — Implementation Plan

Step 9 of the [game editor roadmap](../GameEditorPlan.md#9-input-actions-and-gamepad). Game code asks for "Jump", not for the space bar.

**Done when:** Game1 plays with keyboard and gamepad without the game code knowing which is used.

## Scope

| In this step | Not in this step |
|---|---|
| Actions: buttons, 1D and 2D axes | Input contexts (menu, gameplay). The first game with a menu needs them (step 13) |
| Keyboard, mouse and gamepad bindings, with dead zones, connect and disconnect | Rumble |
| Presses that are right in fixed updates | More than one player: all gamepads act as one |
| A bindings file in the project, edited in the editor | Rebinding by the player. Listening for an input is in the engine, so only a menu and a file per user are missing |
| A prompt text for the device in use | Modifiers (Ctrl + S) in bindings, gestures, double presses |

## Decisions

**GLFW's gamepad API, not XInput.** It is already here, and handles Xbox, PlayStation and other controllers with one button layout. XInput would add rumble, but only for Xbox controllers. Everything goes through `Input`, so the choice can change later.
- It is polled once per frame, so a press shorter than a frame can be missed. Keys and mouse buttons are events and are not missed.

**No contexts yet.** Nothing would use them. A context can later be an optional field of an action, so existing files stay valid.

**A gamepad follows the same rules as the keyboard.** The game does not see it while a tool has captured the input, while the editor has it (`Input::Route::UI`), or while the window is not focused. A button that is held when the game gets the input back counts from its next press.

**Presses are kept until they have been seen.** Actions are read once per frame. `WasPressed` means:

| Where | Meaning |
|---|---|
| `Update` | Pressed in this frame |
| `FixedUpdate` | Pressed since the last fixed update |

- A frame without a fixed update keeps the press for the next one. With several fixed updates in a frame, only the first sees it.
- The same function is used in both: the engine loop tells the actions when a fixed update runs.
- `IsDown` is true at least once per press, also for a tap that is over before anyone looked.
- Mouse movement and the wheel add up between fixed updates in the same way.

**A binding is one input.** W, A, S and D are four bindings of a 2D axis, each with a direction. That keeps the file and the editor simple, and makes rebinding one key a small change.
- A scale per binding turns it around (-1) or sets the sensitivity.
- Keys and sticks add up and are limited to 1, so diagonals are not faster. Mouse movement and the wheel are not limited.
- Any input can be used for any action that it fits: a trigger as a button, a key as an axis.

**The file is `Input.json` in the project's asset folder,** so it is packaged with the assets. The editor saves it when it is changed, and undo changes it back. The level is not involved.
- An unknown input name is a warning and that binding is skipped. A broken file is an error, and the editor does not write over it.

**`InputActions` is loaded by `SceneManager::Init`,** as the module's components are. The editor, the player and the tests all go through it.

## API

```cpp
void PlayerSystem::Update(const ECS::SystemContext& context)
{
	const glm::vec2 move = InputActions::GetAxis2D("Move");	// Right and up are positive.
	if (InputActions::WasPressed("Jump"))
		...
}
text.Draw("Press " + InputActions::GetBindingText("Restart"));	// "Space", or "A" when a gamepad was used last.
```

```json
{
	"format": "RSInput",
	"version": 1,
	"stickDeadZone": 0.2,
	"actions": [
		{ "name": "Jump", "type": "Button", "bindings": [ { "input": "Key/Space" }, { "input": "Gamepad/A" } ] },
		{ "name": "Move", "type": "Axis2D", "bindings": [ { "input": "Key/D", "direction": "Right" }, { "input": "Gamepad/LeftStick" } ] }
	]
}
```

## Steps

1. `InputSource`: a name for every key, mouse and gamepad input. The missing keys in `Key.h`.
2. Gamepads in `Input`: polling, dead zone, routing, simulation for tests, the device used last, and listening for the next input.
3. `InputActions`: values, presses, the file. Called by `EngineLoop` and `SceneManager`.
4. Remote commands: `input.list_actions`, `input.simulate`, `input.stop_simulation`. An agent can then play without hardware.
5. The editor's "Input Actions" window: actions, bindings, "press something", live values, undo.
6. Game1: a "Move" action next to the mouse, "Restart", and the prompt.

## Tests

- **Unit:** names of every input and back; dead zone; gamepad presses, routing, capture and disconnect; every action type and binding; presses with no, one and several fixed updates per frame; taps; two inputs for one action; mouse movement in fixed updates; file round trip, warnings and errors; listening; remote commands; Game1 with keys and with a gamepad.
- **Live:** edit bindings and undo, play Game1 with a simulated gamepad, and the player executable.
