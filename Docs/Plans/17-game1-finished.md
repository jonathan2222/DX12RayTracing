# Step 17: Game1 finished and packaged

Part of the [game editor roadmap](../GameEditorPlan.md#17-milestone-game1-finished-and-packaged).

**Done when:** someone who did not work on it can play the packaged build, and can follow the guide to make an empty game of their own.

## Today

Game1 has a menu, a HUD and a game over screen, but the game itself is the slice of step 6: one speed forever, every kill costs health, nothing gives it back, and nothing explains the rules. It cannot be paused, and Escape closes it. The old Game1 is still in the solution under the name the new one should have.

## The finished game

| Feature | How |
|---|---|
| The rules are explained | Three lines in the main menu |
| Health can be won back | A bit heals 1. An enemy costs health only if it survives the hit |
| It gets harder | Spawners start one after another, and send enemies more often as time goes on |
| Four enemies | Square, Circle, Dart (small, fast, dies at once) and Giant (slow, comes for the player, survives two hits) |
| One can see when the attack comes | The player's square gets brighter until then |
| One can see which enemy is hurt | It gets smaller |
| Pause | Escape, P or Start: Resume, Music, Sounds, Main Menu |
| Sounds | For attacks, kills, bits and game over |
| Best score | Kept between runs, in the main menu and on the game over screen |
| Music and sounds on or off | In the main menu and the pause menu, kept between runs |
| An icon | Of its own |

Everything but the rules is data in the levels and prefabs, made with the editor.

Not in it: levels, upgrades, new art and music, particles, and a menu for the window (F11 is full screen).

## Decisions

**1. A game stops its own time with `SceneManager::SetTimeStopped`.** The editor's Pause stops the UI too, so it cannot be used for a pause menu. While time is stopped there are no fixed updates and systems get a delta time of 0. The UI and the input actions go on, and so do sounds. Loading a level starts time again.

**2. Escape closes a game only if the game does not use it.** If an input action is bound to Escape, the key belongs to the game. On the error screen it always closes.

**3. What a player keeps is in the program's config** (`Config::Map`), which is in the player's folder. It is saved when it changes. Real saved games are still for later.

**4. The volumes a game sets end with it.** When play stops, those from before come back, so a muted game does not mute the editor.

**5. The game's program is called `<Module>`, not `<Module>Player`.** That is what the roadmap asks for Game1, and Build Game finds the program by its name, so it holds for every game and for the template.

**6. The old Game1 goes,** with its shaders and the copies of engine assets that only it used. Build Game copies all assets of a project, so they would be in the packaged game.

## Work

1. Engine: 1, 2 and 4.
2. Remove the old Game1, rename the player (premake, template, `GameBuilder`, docs).
3. Game1's rules, prefabs, levels and icon.
4. Tests for all of it, and a test that plays the game with two simple players, one careful and one not, to check the balance.
5. `Docs/MakingAGame.md`, followed step by step to make a game.
6. Build Game, and play the result from the menu to game over and back.
