# Step 13: Game UI and text

Part of the [game editor roadmap](../GameEditorPlan.md#13-game-ui-and-text).

**Done when:** Game1 has a HUD, a main menu and a game over screen, all made in the editor, readable at 720p and at 4K.

## Today

`TextRenderer` draws text from code: single-byte characters, one texture and one draw call per letter, hard edges, positions in whole pixels from the bottom left. `GameText` puts it on the game's picture, and has to be called every frame. There is nothing to click in a game, and Game1 starts right in the fight.

## Decisions

**1. UI is entities in the level,** not an asset type of its own. Then the Hierarchy, Properties, undo, prefabs, layers and game code work as they are. A UI used in many levels is a prefab.

**2. An entity with a UI Element component is on the screen.** Its place is a rectangle inside that of its parent, or inside the picture if the parent is not UI:

| Field | Meaning |
|---|---|
| Anchor Min, Anchor Max | A part of the parent, from (0, 0) at its top left to (1, 1) at its bottom right. Equal: a point. |
| Pivot | The point of the element that is placed. |
| Position | Of the pivot from the same point of the anchors. Down is positive. |
| Size | How much larger than the anchors' part it is. With a point that is simply its size. |
| Visible | Off: hides it and everything below it. |
| Blocks Input | What is behind it cannot be clicked or navigated to. For the background of a menu. |

Its Transform is not used.

**3. One size for all pictures.** Lengths are pixels in a picture of 1920 x 1080. The scale is the smaller of width / 1920 and height / 1080, so a wider or taller picture gets more room and never less. Anchors keep things at the edges.

**4. What it shows is other components:** UI Image (texture and color), UI Progress Bar, UI Button and Text. They can be combined on one entity. Later in the draw order is on top. UI is always above the level.

**5. Text is one component for both.** With a UI Element it fills that rectangle, without one it is in the world at the entity's transform, between the sprites, and in 3D with a depth test. It has a font, size, color, alignment, wrapping and line spacing.

**6. Fonts are made as they are needed.** Text is UTF-8. A `FontCache` in the `Renderer` keeps one atlas of distance fields for all fonts and adds a letter the first time it is used. What a font does not have comes from the engine's. A changed atlas is a new texture, so frames that are being drawn keep theirs.

**7. Text and UI are drawn by `SpriteRenderer`,** with the same vertices and one shader. A text is one draw call. The edge of a letter is smooth over one pixel at every size. `TextRenderer` and `GameText` are removed. ImGui stays a tool for developers.

**8. The UI sees the input first** and takes what it uses from the input actions, until it is let go. The mouse is used by what it points at. Arrow keys, W/A/S/D, Enter, Space, the D-pad, the left stick and A are used only while there is a button to choose. A HUD without buttons takes nothing.

**9. One button has the focus,** the last one the mouse went over or the keys went to, at first the first one. A click counts when the mouse button is let go over the same button; a key counts when it is pressed.

**10. The game asks what was clicked,** as it asks for input actions: `UISystem::WasClicked(context, "Play")`, with the name in the button's Action field, or with the entity.

**11. Starting a new game is the game's own business.** The game state survives a new level, so Game1 clears its score. The engine only gets `SceneManager::RequestQuit`: it closes the player, and in the editor it stops playing.

**12. The Canvas gets a third view, UI,** next to 2D and 3D. It shows the picture's frame with the UI alone. Click to select, drag to move, drag the handles to resize, both with snapping. The shape of the picture is that of the Game window. A list of common anchors in Properties keeps the element where it is.

## Work

1. `Render/FontCache.*`: UTF-8, atlas, layout with alignment, wrapping and kerning. `SpriteRenderer`: text batches and smooth edges.
2. Components, `Scene/UI.*` (layout), `Scene/UISystem.*` (input), `InputActions::Consume`, `ui.state` for remote control.
3. `SceneTarget::ui` for the player and the Game window. Remove `TextRenderer` and `GameText`; the old Game1 uses the new calls.
4. Editor: the UI view, menus to add UI, anchors, fonts and text over several lines in Properties.
5. Game1: `Menu.level.json` with Play and Quit, HUD and game over screen in `Main.level.json`, entity references from a `Hud` component.
6. Tests: UTF-8, layout of text and of elements at several picture sizes, input and consumption, drawing, Game1's whole path from the menu to a second game.

## Not in this step

Sliders, check boxes, text fields and scrolling, automatic lists and grids, animation, rotated UI, images with fixed corners, outlines and shadows, right-to-left and joined scripts, several colors in one text, translation, saved volumes.
