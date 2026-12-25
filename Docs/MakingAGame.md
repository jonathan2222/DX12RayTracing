# Making a game

From nothing to a game that others can play: a new project, a level, a rule written in C++, and a folder to give away. Game1 (`Projects/Games/Game1`) is a finished example of everything here.

You need Visual Studio with C++, and this repository built once ([README](../README.md#build)). You also need any editor of it, such as **Editor** or **Game1Editor**.

## 1. Make the project

1. Start an editor and choose **File > New Game**.
2. Type a name, such as `Coins`, and press **Create**. The name is used in the code, so only letters and digits. What players see can be changed later.
3. The Build Game window shows the progress. After a few minutes press **Open Its Editor**.

A game's code is part of its editor, so every game has its own: `CoinsEditor`. It is also in the solution, in `Projects/Games/Coins`:

| File or folder | What |
|---|---|
| `Coins.rsproject` | Name, start level, icon and window |
| `Assets/` | Levels, prefabs, textures, sounds, and `Input.json` |
| `Module/` | The code of the game |
| `EditorMain/`, `PlayerMain/` | `main()` of the editor and of the game. They need no changes |

Run Premake again after you add or move a `.cpp` or `.h` file (see the [README](../README.md#build)).

## 2. Play it

Press **Play** in the bar at the top, or F5. The square moves with W, A, S and D, or a gamepad. Escape gives the keyboard back to the editor, and Shift+F5 stops. **What you change while the game plays is not kept.**

## 3. Build a level

- **Hierarchy** lists the entities, in layers. A later layer is drawn on top. Right-click to add an entity, a sprite or a camera.
- **Canvas** is where you move things. A 2D level is measured in units, and the camera sees 1080 of them from top to bottom.
- **Properties** shows the components of the selected entity. A component is a piece of data, such as a Sprite. **Add Component** adds one.
- **Assets** shows the files. Drag a texture or a prefab into the Canvas to use it, and drop files from Explorer to import them.

Save with Ctrl+S. Ctrl+Z undoes everything, also deleting.

## 4. Write a rule

The game has *components*, which are data, and *systems*, which do something with them. Here is a coin that the player picks up. Close the editor first: it cannot be compiled while it runs.

In `Module/Components.h`, inside the namespace:

```cpp
	struct CoinComponent
	{
		int32 value = 1;
	};

	// Kept in the game state, also when another level is loaded.
	struct Score
	{
		int32 coins = 0;
	};
```

In `Module/CoinsModule.cpp`, in `RegisterComponents`. This is what the editor shows and what is saved in the level:

```cpp
				ComponentReflection::Register<CoinComponent>("Coin")
					.Field("Value", &CoinComponent::value).Range(0, 100);
```

And in `RegisterSystems`:

```cpp
				RS::SystemRegistry::Register<CoinSystem>();
```

In `Module/Systems.h`, inside the namespace:

```cpp
	class CoinSystem final : public RS::ECS::System
	{
	public:
		const char* GetName() const override { return "Coins Coin"; }
		void FixedUpdate(const RS::ECS::SystemContext& context) override;
	};
```

In `Module/Systems.cpp`, add these includes and the function (the function goes inside the namespace):

```cpp
#include "Scene/Level.h"
#include "Scene/SceneManager.h"
```

```cpp
	void CoinSystem::FixedUpdate(const ECS::SystemContext& context)
	{
		context.registry.Each<PlayerComponent, WorldTransformComponent>([&](ECS::Entity, PlayerComponent&, WorldTransformComponent& player)
			{
				context.registry.Each<CoinComponent, WorldTransformComponent>([&](ECS::Entity coin, CoinComponent& component, WorldTransformComponent& world)
					{
						if (glm::distance(glm::vec2(player.matrix[3]), glm::vec2(world.matrix[3])) > 80.f)
							return;
						Score& score = SceneManager::Get()->GetGameState().Get<Score>();
						score.coins += component.value;
						RS_LOG_INFO("Coins: {}", score.coins);
						context.pLevel->GetCommands().DestroyEntity(coin);
					});
			});
	}
```

Compile **CoinsEditor** and start it. Then:

1. Add a sprite, name it "Coin", and make it small and yellow in Properties.
2. **Add Component > Coin.**
3. Right-click it in the Hierarchy and choose **Create Prefab**. Now you can drag as many as you want from Assets into the level, and a change to the prefab changes them all.
4. Save, and press F5.

Rules to remember:

- `FixedUpdate` runs 60 times per second and is for rules. `Update` runs once per picture and is for input and movement. Multiply movement by `context.deltaTime`.
- Create and destroy entities with `context.pLevel->GetCommands()`, never directly: other systems are using them.

## 5. What else there is

| You want | Use | Example in Game1 |
|---|---|---|
| Keys and gamepads | The Input Actions window, then `InputActions::WasPressed("Jump")` | Pause |
| Spawn things | `GetCommands().SpawnPrefab("Enemy.prefab.json", layer, position)` | `SpawnEnemy` |
| Another level | `SceneManager::Get()->RequestLevel("Level2.level.json")` | `MenuSystem` |
| Another level without waiting for it | `SceneManager::Get()->PreloadLevel("Level2.level.json")` some seconds before | None: see the comment in `Scene/SceneManager.h` |
| Text, bars and buttons | UI Element with Text, UI Progress Bar or UI Button, and `UISystem::WasClicked(context, "Play")` | `Menu.level.json` |
| Sounds and music | The Sound component, and `SoundSystem::Play(context, entity)` | `CombatSystem` |
| A pause menu | `SceneManager::Get()->SetTimeStopped(true)` | `MenuSystem` |
| Something the player keeps | `Config::Map["Coins/Best"]`, then `Config::Get()->Save()` | `Saved` in `Systems.cpp` |
| Characters that move | The Animator component, and `AnimationSystem::Play` (see below) | None: see `Sandbox.level.json` of the engine |
| Bodies that fall and collide | Rigid Body and Collider components | None: see [the plan](Plans/10-physics.md) |
| A character that walks, with walls, steps and slopes | `PhysicsSystem::GetWorld(context).MoveCharacter(shape, position, velocity, deltaTime)` each frame | None: see the comment in `Physics/PhysicsWorld.h` |
| Characters that find a way around things | `NavigationGrid`: `Build` once the level has started, then `FindPath` | None: see the comment in `Physics/NavigationGrid.h` |
| A look of its own for the whole picture | The Post Process component, with a shader in the game's `Shaders` | None: see `Scene/PostProcess.h` |
| A screenshot | `Renderer::Get()->RequestScreenshot(path, done)`, or `renderer.screenshot` in the [remote control](EngineMCP.md) | None |

Escape closes the game, unless one of its input actions uses the key.

The comments at the top of the engine's headers say how each part is used. Start with `Scene/SceneManager.h`, `ECS/System.h`, `Core/InputActions.h` and `Scene/UISystem.h` in `Projects/Engine/Src`.

## 6. Characters that move

A character is an FBX file with a skeleton and animations, such as the engine's `WW1Soldier_LowPoly.fbx`. Export it with the mesh, the armature and all actions; the engine makes meters and Y up of it.

1. Put the file in `Models`, and drag it from Assets into the Canvas.
2. **Add Component > Animator**, and choose an **Animation**. Animations can also be in other files, if their joints have the same names: add those to **Animation Files**.
3. Press **Play** next to **Preview** to see it. That is not saved, and does not change the level.

The cyan lines on a selected character are its joints. Without code it plays its animation when the game starts. A system can play others:

```cpp
#include "Scene/AnimationSystem.h"

// In Update. Playing what plays already does nothing, so it can be called every time.
AnimationSystem::Play(context, soldier, isMoving ? "Walk_PortArms" : "Idle_PortArms", { .fade = 0.2f });

// Go on with the same movement in another version of it.
AnimationSystem::Play(context, rifle, "Aim_Shoot", { .fade = 0.1f, .loop = false, .time = secondsSinceTheShot });
```

**Only a part of the body.** Choose a joint under **Layers**, such as `spine_01`. That joint and all below it become layer 1, which plays over the rest of the body: the soldier aims or reloads while the legs walk on.

```cpp
AnimationSystem::Play(context, soldier, "Aim", { .layer = 1, .fade = 0.2f });
AnimationSystem::Stop(context, soldier, { .layer = 1, .fade = 0.2f });

// This one goes away by itself at its end.
AnimationSystem::Play(context, soldier, "Reload", { .layer = 1, .fade = 0.2f, .loop = false });
if (AnimationSystem::IsFinished(context, soldier, 1)) ...
```

**Things in its hand.** Make the lamp or the sword a child of the character, add a **Joint Attachment** and choose the joint. Its Transform is then relative to that joint.

- A collider does not follow the animation. Give a character a capsule.
- The picture shows the poses, but rules in `FixedUpdate` should not depend on where a hand is.
- Each character that is animated costs time on the graphics card, for its shape and its shadow. The [plan](Plans/18-skeletal-animation.md) has numbers.

## 7. Give it to others

1. **File > Project Settings:** the name, your company, an icon, the start level and the window. If the game is too slow in large windows, set a Max Render Height: the level is drawn with fewer pixels, and the UI stays sharp.
2. **File > Build Game,** then **Build**. It takes some minutes the first time.
3. Press **Run** to try it, and **Show in Explorer** to find the folder. Give away the whole folder.

It runs on a Windows PC with a DirectX 12 graphics card, and needs nothing else. If it does not work for someone, its log is in `%LOCALAPPDATA%/<Company>/<Name>/Logs`.

**Before you release it,** go through the [release checklist](ReleaseChecklist.md). The default font must be replaced, among other things.
