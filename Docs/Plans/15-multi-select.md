# Step 15: Multi-select, copy and paste

Part of the [game editor roadmap](../GameEditorPlan.md#15-multi-select-copy-and-paste).

**Done when:** moving, editing or deleting twenty entities is one action and one undo step.

## Today

`EditorSelection` holds one entity, one layer or the level. Every window and the undo history look at `selection.entity`. Ctrl+D copies one entity next to itself, and nothing can be taken to another level.

## Decisions

**1. The selection is a list with a main entity.** `EditorSelection::entity` stays, as the one that was selected last, so code that needs only one keeps working. `entities` has all of them. Layers and the level are still selected alone. `editor.select` takes `entities` too, and `editor.get_selection` answers as before plus the list.

**2. What is below a selected entity goes with it.** Moving, copying and deleting work on the topmost of the selected entities, so a child that is selected with its parent does not move twice.

**3. The gizmo is in the middle of the selection,** and turns and scales the whole group around it. A button in the toolbar changes that to each entity around its own origin. The axes are the world's, or with Local those of the main entity. All matrices are calculated from those at the start of the drag, so errors do not add up.

**4. Mouse and keys**

| Input | Hierarchy | Canvas |
|---|---|---|
| Click | Select one | Select one |
| Ctrl + click | Add or remove | Add or remove |
| Shift + click | Everything between | Add or remove |
| Drag | Move all that are selected in the tree | On an entity: move all that are selected. On nothing: select with a box |
| Ctrl or Shift + drag | | Add with a box, also when it starts on an entity |
| Ctrl+A, C, X, V, D and Delete | The same in both | |

The box takes what it touches, except in hidden and locked layers. A large background is best kept in a locked layer.

**5. Properties shows the components that all of them have.** A field whose values differ says so. Changing it sets it on all of them; for a vector only the number that was changed. A list that differs cannot be edited for all at once. Prefab overrides are shown for one entity only.

**6. The clipboard is the one of Windows, with JSON in the form of a level file.** So it works between levels, and between two editors. Prefab instances stay instances.

**7. Pasting**

- It goes next to the main entity, or into the selected layer. Ctrl+Shift+V pastes below the main entity. "Paste Here" in the Canvas puts the group under the mouse.
- Entities keep their place in the world, also below another parent. UI keeps its settings instead.
- An entity keeps its id if the level does not have it. So cut and paste does not break what refers to it.
- References between pasted entities refer to the pasted ones. A reference to an entity that was not copied stays if the level has it, and is cleared otherwise.

## Work

1. `Scene/EntityGroup.*` in the engine: the topmost of a list, move, delete, duplicate, copy and paste.
2. `ComponentReflection`: compare a field of two components, and copy it. `SetWorldMatrix` moves from the Canvas to `TransformSystem`.
3. `EditorSelection`, the undo history (selection, and labels that count), remote commands `editor.copy` and `editor.paste`.
4. Hierarchy, Canvas (box, gizmo, dragging), UI view, Properties, the Edit menu.
5. Tests for 1 and 2, with prefabs, references and broken clipboards.

## Not in this step

Selecting several layers or assets, groups, aligning and distributing, and changing several prefab instances back at once.
