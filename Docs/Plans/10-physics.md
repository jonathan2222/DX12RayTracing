# Step 10: Physics — Implementation Plan

Step 10 of the [game editor roadmap](../GameEditorPlan.md#10-physics). Things fall, stack and touch.

**Done when:** a level with falling, stacked and trigger bodies behaves the same on every run on the same machine, and Stop restores it.

## Scope

| In this step | Not in this step |
|---|---|
| 3D physics with Jolt | 2D physics. Game1 keeps its own box tests |
| Colliders: box, sphere, capsule, cylinder, convex hull, mesh | Terrain, soft bodies, vehicles |
| Dynamic, kinematic and static bodies, and triggers | Joints between bodies |
| Named collision layers, edited in the editor | A character controller: the next game is not chosen. A capsule with locked rotation works until then |
| Enter and exit events, raycasts, overlap tests, forces | Sweeping a shape through the level |
| Drawing between two fixed updates | |
| Collider outlines in the Canvas and the Game view | |

## Decisions

**Jolt, 3D only.** The next game is 3D. Jolt is a submodule in `Externals`, pinned to v5.7.0, built by our own `Externals/JoltPhysics.lua`. Only `Src/Physics` includes its headers, so games do not depend on it.

**What an entity is follows from its components.**

| Components | Body |
|---|---|
| Collider | Static: does not move, but can be moved |
| Collider and Rigid Body | Dynamic, or kinematic: moved by the game, and pushes others |
| Collider with "Trigger" | Reports what is inside. Stops nothing, and follows its entity |

- The colliders of an entity with a Rigid Body and of its descendants make up one body, until a descendant has a Rigid Body itself. That is how one body gets several shapes.
- A trigger is always a body of its own. It does not report the rigid body it is attached to.

**Who owns the transform**

| Body | Owner |
|---|---|
| Dynamic | Physics. It writes the entity's position and rotation after each fixed update |
| The others | The entity. Physics follows it |

- When something else moves a dynamic body's entity, or an ancestor of it, the body is moved there and keeps its velocity. Undoing or editing while paused works the same way.
- Parenting does not connect bodies: the child of a dynamic body that has a Rigid Body itself moves on its own.
- Scale belongs to the entity and scales the shape. Spheres and capsules stay round, using the largest scale. Physics never changes it.
- The velocity is in the Rigid Body component, so it can be set in the editor and read and written by the game.

**Physics runs first in the `Default` phase of the fixed update,** before the game's systems. They see the new positions and this step's events. What they change is used in the next step.

**Jobs run on the engine's `JobSystem`,** so there is one set of threads. Without workers, as in most tests, everything runs on the calling thread.

**The same on every run.** Jolt gives the same result for the same calls in the same order, whatever the number of threads. So the engine keeps its side in order too: bodies are created in the level's draw order, and events are sorted by the order in which the bodies were made. Debug and Release builds may differ from each other.

**Events are a list, not callbacks.** `GetEvents()` has what began and ended to touch in this fixed update. Bodies that fall asleep still touch. A pair of bodies has one event, however many colliders touch.

**Interpolation does not change the simulation.** `WorldTransformComponent` always has the real transform. When a body is drawn between two fixed updates, it and its descendants get a `RenderTransformComponent` that the renderers and cameras use instead. This shows a body up to one fixed update late. It can be turned off per body.

**Collision layers are the project's,** in `Assets/Physics.json`, not the level's: prefabs are used in many levels. A collider has the layer's name. There are at most 32, and "Default" always exists.

**Gravity is a level setting.** A unit is a meter.

## API

```cpp
void GameSystem::FixedUpdate(const ECS::SystemContext& context)
{
	PhysicsWorld& physics = PhysicsSystem::GetWorld(context);
	for (const CollisionEvent& event : physics.GetEvents())
	{
		if (event.isTrigger && event.IsEnter() && event.Has(goal))
			Win(event.GetOther(goal));
	}
	if (const std::optional<RaycastHit> hit = physics.Raycast(position, down, 1.1f))
		...
	physics.AddImpulse(ball, { 0.f, 5.f, 0.f });
}
```

```json
{ "format": "RSPhysics", "version": 1, "layers": [ { "name": "Default" }, { "name": "Player", "ignores": [ "Debris" ] }, { "name": "Debris" } ] }
```

## Steps

1. Jolt in the build. `CollisionLayers` and its file.
2. Components, gravity in the level settings, transform helpers.
3. `PhysicsWorld`: bodies from components, stepping, writing back, events, queries.
4. `PhysicsSystem`, and interpolation in the renderers and cameras.
5. Remote commands: `physics.state`, `physics.raycast`.
6. The editor: collider outlines, a Physics window for the layers, a collider that fits the mesh when it is added.
7. A test level in the Sandbox's assets: a stack, falling shapes, a trigger and a ramp. (No moving platform: nothing in the engine moves one without game code. A unit test has it.)
8. Tests: shapes, scale, parents, teleporting, events with sleeping bodies, layers, queries, the same result twice and with different numbers of threads, Stop.

## Risks

- **Two owners of one transform.** Physics remembers what it wrote. Only a difference from that counts as a change by someone else.
- **Defines that differ between Jolt and the engine** break its types without an error. Both get them from one function in the build script.
- **Shapes that Jolt refuses,** such as a hull of a flat mesh: a box is used instead, with a warning. Moving bodies cannot have a mesh shape, so they get its convex hull.
