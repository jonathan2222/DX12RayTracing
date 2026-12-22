# Step 7: Component fields and stable ids — Implementation Plan

Step 7 of the [game editor roadmap](../GameEditorPlan.md#7-component-fields-and-stable-ids). Components can describe what games need, including "my target is that door".

**Done when:** a reference survives save, load, duplicate, undo and Play/Stop, and the existing levels still open.

## Scope

| In this step | Not in this step |
|---|---|
| Enum, entity reference, asset and list fields | Lists of structs. A list's element is a field description, so they can be added |
| Ranges, tooltips and groups for Properties | Fields shown only when another one has some value |
| A stable id per entity, in the level file | Stable ids for layers. A layer is still found by its position |
| Widgets: dropdown, entity picker with drag and drop, file picker, list editor | Asset ids that survive renaming a file (step 14) |
| Level file version 2, remote commands | References from one level to another |

## Decisions

**An id is a random number from 1 to 2^53 - 1, unique in its level.**
- Not a counter: after deleting the last entity and loading again, a counter gives its id to a new entity, and old references would point to that one. Two people adding entities in two branches would also get the same ids.
- Not more than 53 bits: it then fits every JSON reader, so files and remote commands can use plain numbers.
- The `Level` gives ids and guarantees that they are unique. It keeps them itself, not in a component, so an entity made with `LevelCommands` has its id at once.
- Two entities with the same id in a file (merged or copied by hand): the first keeps it, the other gets a new one, with a warning.

**A component holds an id (`EntityRef`) and looks it up on use** with `Level::Resolve`.

| | Raw handle, resolved at load | Id, looked up on use |
|---|---|---|
| Load, undo, Stop | A second pass over every component | Nothing to do |
| Target deleted | The id is lost, so it cannot come back with undo | Resolves to nothing. Undoing the delete brings it back |
| Cost | None | One hash lookup |

**Duplicate** changes references between the copied entities to the copies. References to anything else stay. This needs the fields' descriptions, so references in components that this build does not know are not changed.

**A deleted target leaves the reference as it is.** Properties shows "(missing)". Nothing is cleared behind the user's back, and an id is never used again.

**Undo and Stop keep ids**, as they restore the level from its document. The history stores the selected entity's id and names changes by comparing ids, not positions.

**Remote commands use the stable id as `id`.** An id from before an undo or a Stop is still right after it. References use the same numbers.

**Enums are stored by name**, so values can be reordered in code. A value without a name is stored as a number.

**Assets are strings with a kind** (texture, mesh, level, sound). They replace the `AssetPath` and `MeshPath` hints. C++ and files keep the same strings.

**Ranges limit the widgets only.** Files and remote commands can go beyond them, so a level does not change when a range does.

**Level file version 2** adds `"id"` to entities. Version 1 files get new ids when they are loaded, which does not count as an unsaved change. Older builds refuse version 2.

**The Hierarchy selects when the button is released.** It selected on press, so dragging an entity to a reference replaced the Properties being edited.

## API

```cpp
struct DoorComponent
{
	enum class Kind { Wood, Iron };
	Kind kind = Kind::Wood;
	EntityRef opensWith;
	std::vector<EntityRef> guards;
	std::string sound;
	float speed = 1.f;
};

ComponentReflection::Register<DoorComponent>("Door")
	.Enum("Kind", &DoorComponent::kind, { {"Wood", DoorComponent::Kind::Wood}, {"Iron", DoorComponent::Kind::Iron} })
	.Field("Opens With", &DoorComponent::opensWith).Tooltip("The key.")
	.Field("Guards", &DoorComponent::guards)
	.Group("Opening")
	.Asset("Sound", &DoorComponent::sound, AssetKind::Sound)
	.Field("Speed", &DoorComponent::speed).Range(0.f, 10.f);

ECS::Entity key = level.Resolve(door.opensWith);	// Null if none or deleted.
door.opensWith = level.GetRef(key);
```

## Steps

1. `EntityRef`, ids in `Level`, duplicate, `LevelSerializer` version 2.
2. Field types, ranges, tooltips and groups in `ComponentReflection`.
3. `SceneRemote`: ids, checked references, and the new details in `scene.component_types`.
4. Editor: `EditorHistory` by id, Hierarchy, and `FieldWidgets` (taken out of `Properties`).
5. Use them: ranges and tooltips for the built-in components and Game1's, and a reference in Game1's spawner (which entity the enemies fly past; empty: the spawner).

## Tests

- **Unit:** ids are unique and kept through save, load, duplicate and `LevelCommands`; references survive save, load, duplicate, undo's restore and Play/Stop; deleted targets; duplicate ids in a file; version 1 files; each field type to and from JSON, with bad values; remote commands.
- **Live:** pick and drag a reference, edit a list, undo, Play and Stop, save and open again.
