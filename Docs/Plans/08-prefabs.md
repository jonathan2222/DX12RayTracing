# Step 8: Prefabs — Implementation Plan

Step 8 of the [game editor roadmap](../GameEditorPlan.md#8-prefabs). Make an enemy once, place it many times, and spawn it from code.

**Done when:** changing a prefab changes its instances in every level, except for overridden fields, and Game1's enemies are spawned from prefabs.

## Scope

| In this step | Not in this step |
|---|---|
| Prefab files, instances linked to them, overrides | Showing and picking prefabs with thumbnails (asset browser, step 14) |
| Prefabs in prefabs, and variants (a prefab whose root is an instance) | Noticing that another program changed a prefab file (step 14) |
| Create, place, open, apply, revert, unpack: editor and remote commands | Moving a prefab's entities to other parents within an instance. Unpack it first |
| Spawning from a system | Pools of spawned entities |
| Game1's enemies | Game1's bits, which the code makes and scatters |

## Decisions

**Instances are linked, and an override is a difference.** In an open level an instance is ordinary entities, so the canvas, systems and Properties need no special cases. When it is saved, what equals the prefab is left out. The other way, a list of overridden fields kept by every piece of code that changes something, would miss changes by the gizmo, the remote commands and later tools. The cost: a field that is changed to the prefab's own value is not an override, and follows the prefab again.

**Everything goes through the level's JSON.** `Collapse` turns an entity tree into an instance, and `Expand` turns it back. Saving, undo and Play/Stop use the same JSON, so they need no code of their own.

**The place of an instance is its own.** The position and rotation of its root are always saved, and never count as overrides. The scale and the name follow the prefab.

**Ids are calculated.** An entity of an instance has the id `prefab entity's id XOR hash(instance root's id)`.
- It is unique within the instance, and the same every time the level is loaded. References to it survive.
- An entity that is added to a prefab gets its id in every level, also in those that are not saved again.
- It can be reversed. A selection that becomes a prefab keeps its ids, and so do the references to it.

**Prefabs may contain prefabs.** A prefab file has the same entities as a level file, so an instance in it is written the same way. A level only knows the outermost one: overrides are relative to that prefab as a whole. Applying them to it writes them as overrides of the inner prefab. A prefab that contains itself is an error.

**When the prefab has changed since,** an override whose entity or component is gone is kept in the file and not used. It works again if the entity returns. "Revert all" removes it.

**A missing prefab file loses nothing.** The instance is an empty entity in the right place, and is saved as it was.

**A prefab is edited as if it were a level** with one root. Undo, the canvas and Properties work as usual. Saving it reloads the prefab.

**A prefab file is not part of the undo history,** as with level files. Undoing an "apply" does not bring back the old file, so the instance looks the same: what it overrode now equals the prefab.

**Level file version 3.** Older builds would read an instance as an empty entity and save it like that, so they must refuse it.

## Files

```
Prefabs/Square.prefab.json
{
	"format": "RSPrefab", "version": 1, "dimension": "2D",
	"root": { "id": 11, "name": "Square", "components": { ... }, "children": [ ... ] }
}

An instance in a level or a prefab. Only "id" and "prefab" are always there.
{
	"id": 42, "prefab": "Square.prefab.json",
	"name": "Boss",
	"components": { "Transform": { "Position": [0, 0, 0], "Rotation": [0, 0, 0] }, "Enemy": { "Attack": 30 } },
	"addedComponents": { ... }, "removedComponents": [ "Velocity" ],
	"children": [ entities added to it ],
	"entities": { "<id in the prefab>": { the same, for an entity below the root } },
	"removed": [ ids in the prefab ]
}
```

## API

```cpp
// In a system. The rest of the entity comes when the commands are applied, before the Add.
ECS::Entity enemy = commands.SpawnPrefab("Square.prefab.json", layer, position);
commands.Add<VelocityComponent>(enemy, { .velocity = velocity });

// Elsewhere.
ECS::Entity enemy = Prefabs::Instantiate(level, "Square.prefab.json", layer);

// A field that names a prefab.
.Asset("Enemies", &EnemySpawnerComponent::enemies, AssetKind::Prefab)
```

## Steps

1. `Scene/Prefab`: files, cache, `Expand`, `Collapse`, ids. `LevelSerializer` version 3, `Level::DuplicateEntity`.
2. Create, apply, revert, `LevelCommands::SpawnPrefab`, `SceneManager` (open and save a prefab, reload), remote commands.
3. Editor: prefab colors and menus in the Hierarchy, overrides in Properties, opening and leaving a prefab, "Add Prefab".
4. Game1: `Square` and `Circle` as prefabs. The spawner has a list, and picks one at random: a prefab that is listed twice comes twice as often.

## Tests

- **Unit:** each kind of override through save and load; ids and references; a changed prefab with instances, open and in a file; nested prefabs and variants; create, apply and revert; missing files, cycles and entities that are gone; duplicate, undo, Play/Stop; spawning; Game1's own prefab files; remote commands.
- **Live:** create a prefab, place it, override, apply and revert, edit the prefab and go back, play Game1.
