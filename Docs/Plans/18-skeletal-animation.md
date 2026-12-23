# Step 18: Skeletal Animation — Implementation Plan

Step 18 of the [game editor roadmap](../GameEditorPlan.md#steps). Characters move: a mesh with a skeleton plays the animations of its file. The renderer it builds on is described in the [renderer plan](../RendererPlan.md).

**Done when:** the WW1 soldier stands and walks in the Sandbox level, fades from one to the other, aims while its legs walk, holds something in its hand and casts a moving shadow. It looks the same in the Canvas, the Game window and a built game.

## Scope

| In this step | Not in this step |
|---|---|
| Skeletons, skin weights and animations from FBX files | glTF. Morph targets (faces) |
| Animations from other files with the same joint names | Retargeting to a skeleton with other proportions |
| Play, loop, speed, and a fade from one animation to the next | State machines and blend trees |
| Layers: an animation for a part of the body, over that of the whole (aim while walking) | Additive layers, such as a lean or recoil on top of any pose |
| Skinning on the GPU, with ray traced shadows | Levels of detail |
| Entities attached to a joint | Inverse kinematics, ragdolls, colliders that follow joints |
| Preview in the editor | An animation editor |
| | Root motion, and events at a time in an animation |

## Today

- `FBXLoader` tells OpenFBX to skip skins, bones and animations. OpenFBX can read all three.
- `FBXLoader` ignores the transforms of the nodes. In the soldier's file the meshes are turned by -90 degrees and scaled by 100, so they matter as soon as there are joints.
- `Mesh.rshader` fetches vertices itself, from `vertexOffset` in a buffer that is bound per draw. It can read skinned vertices without a change.
- A bottom level structure (BLAS) is built once per mesh and submesh, and is shared by all entities with that mesh. Two soldiers in different poses need one each.
- Culling has one bounding box per batch.
- The test asset exists: `Assets/Characters/WW1Soldier/WW1Soldier_LowPoly.fbx`, with four meshes, about 34 000 triangles, about 60 joints, and the animations Idle, Walk and Rest. It is not in `Models`, so the engine does not find it yet.

## Decisions

**1. Skin in a compute shader, not in the vertex shader.** Ray traced shadows need the posed triangles in a buffer anyway. Once they are there, the draw, every view and the shadows share them. `Mesh.rshader`, `MeshCull.rshader` and `MeshRaytracingInstances.rshader` stay as they are.

**2. Each animated entity has its own batches.** It has its own vertices, bounds and BLAS, and a batch already holds one of each. So an animated mesh costs one indirect draw per submesh, where static ones still share theirs. If many characters make this too slow, they can share draws with a vertex offset in the free padding of `MeshInstance`.

**3. Only entities with an Animator pay.** A skinned mesh without one is drawn in its bind pose, as a static mesh, on today's path.

**4. Stay with FBX and OpenFBX.** The loader and the asset are there. OpenFBX reads curves as straight lines between keys: right for Blender, which writes a key per frame, and less exact for files with few, curved keys. If such files turn up, replace the library. Only `FBXLoader` knows it.

**5. Files with a skeleton are converted to meters, with Y up.** Node transforms, the unit and the up axis are applied to vertices, joints and animations alike, so joints have a scale of about 1 and attached things keep their size. Files without a skeleton load exactly as before, so no level changes.

**6. Animations are resampled when they are loaded,** to 30 poses per second with position, rotation (quaternion) and scale per joint. Playing is then a lookup and a blend, without curves or Euler angles. A minute with 60 joints takes about 4 MB; compression can come later.

**7. An animation is named by its file and its name.** The files of the mesh and of the Animator's list are searched in order. "WW1_Soldier_Rig|Walk_PortArms" is called `Walk_PortArms`; if two are left with the same name, they keep the full one. FBX files stay assets of the kind Mesh, because no two kinds may share an extension. A file with animations but no mesh is valid in the list.

**8. Poses are for the picture, not for the rules.** They are updated once per frame, not in fixed updates. Game rules should not depend on where a hand is. If one has to, that needs a pose per fixed update, which is not in this step.

**9. State is not saved.** The Animator component has what the user sets. The time, the fade and the pose are in a component that is not registered for level files, like `RenderTransformComponent`.

**10. A layer is a joint and everything below it.** The Animator has a list of joint names. Layer 0 is always the whole body, and each name in the list adds a layer over those before it: with `spine_01`, layer 1 is the upper body. A name is enough for "legs and arms", needs no new kind of field (component fields can be lists of names, but not of structures), and can be changed in Properties.
- Each layer has its own animation, time and fade. A layer without an animation does nothing.
- A layer replaces the joints' poses relative to their parents. So the upper body still moves with the hips: natural for carrying and reloading, but a rifle that aims sways a little with the walk. Keeping the aim still in the world is for additive layers or inverse kinematics.
- Stopping a layer fades it out to the layers below. An animation in it that does not loop does so by itself at its end, so a reload needs one call.

**11. Limits:** at most 4 layers; 4 joints per vertex (the strongest, made to add up to 1) and 256 joints per skeleton. A file with more joints is loaded without its skeleton, and the log says why.

## Data

**`Render/Skeleton.h`**
- `Skeleton`: per joint its name, parent (always before the child), bind pose and inverse bind matrix.
- `AnimationClip`: name, length, rate, and the poses. Joints are found by name when it is first used with a skeleton. A joint that the clip lacks keeps its bind pose.
- `SkeletalPose`: position, rotation and scale per joint. Functions sample, blend and turn it into matrices. They know nothing of entities or the GPU, so they are easy to test.

**`MeshAsset`** gets a stream `skin` (4 joint indices and 4 weights of 8 bits: 8 bytes per vertex), its `Skeleton`, and per joint the box around the vertices it moves. The posed boxes together always contain the posed mesh, so culling gets correct bounds without looking at vertices.

**Components**

| Component | Fields |
|---|---|
| Animator | Animation, Animation Files, Speed, Loop, Play On Start (all of layer 0), Layers (joint names) |
| Joint Attachment | Joint, by name. The entity follows that joint of its parent, and its own transform is relative to it |

## API

```cpp
AnimationSystem::Play(context, soldier, "Walk_PortArms", { .fade = 0.2f, .loop = true });
AnimationSystem::Play(context, soldier, "Aim", { .layer = 1, .fade = 0.15f, .loop = true });	// The legs walk on.
AnimationSystem::Stop(context, soldier, { .layer = 1, .fade = 0.3f });
AnimationSystem::IsFinished(context, soldier, 1);			// The layer's, of one that does not loop. Without a number: layer 0.
AnimationSystem::GetJointMatrix(context, soldier, "head");	// In the world.
```

Playing the animation that the layer already plays does nothing, so a system can call `Play` in every update. A new fade that starts during another one starts from the pose of that moment, so nothing jumps.

## A frame

1. Game systems run (`Default`) and call `Play`.
2. `AnimationSystem` runs in the `Transform` phase, before `TransformSystem`. It moves the time of each layer on, blends the layers from the first to the last and makes the poses, in parallel, in a `SkeletalPoseComponent`. Missing components are added first, on one thread, as `TransformSystem` does.
3. `TransformSystem` places attached entities with the joint's matrix.
4. `MeshRenderer::Extract` gives each animated mesh its own group, bounds and a range in this frame's skinned buffers.
5. New passes in the render graph:

| Pass | Queue | Work |
|---|---|---|
| Mesh Instances (exists) | Copy | Also uploads the joint matrices |
| Mesh Skinning | Async compute | `MeshSkinning.rshader`: bind pose + weights + joint matrices → positions and attributes |
| Mesh Skinned BLAS | Async compute | Builds the structures of the animated meshes, before the TLAS |

The skinned buffers have the layouts of `Mesh Positions` and `Mesh Attributes`. They are transient, 48 bytes per vertex. The structures are not transient: their address is needed in `Extract`, so `MeshRenderer` keeps one per entity and frees it when it is unused, as it does for static meshes.

## Work

Each part is tested in Debug, Release and Production before the next one starts.

### 1. Loading (done, December 2026)
- `FBXLoader` returns skeleton, skin and animations. Vertices are only merged when their weights are equal too.
- A mesh without a skin, in a file that has a skeleton, follows the joint it hangs on with full weight.
- An animation cache by path, cleared by `Assets::Reload`.
- Copy the soldier's FBX to `Assets/Models`.

**Tests:** the soldier's joints, parents and animation names and lengths. Weights add up to 1. The bind pose gives back the vertices. The first pose of Idle has the size of `WW1Soldier_LowPoly_Static.fbx`. All existing models load as before.

**Built:** `Render/Skeleton.*`, `Render/AnimationClip.*` (`Animations::Get(file)`), and the skin in `MeshAsset`. The soldier's mesh, or its animations, load in about 50 ms in Release.
- The empty nodes below a joint are joints too: Blender's empties are often places to hold things.
- The length of an animation is that of its keys, not what the file says about its takes.
- OpenFBX skips skins when it is told to skip blend shapes, so it reads those too.
- The soldier's materials are in the order gear, rifle, head, uniform. In the static file the rifle is first. Mind this when the level changes to the skinned one.

### 2. Poses and the Animator (done, December 2026)
- Sampling, blending, `AnimatorComponent`, `AnimationSystem`, registration in `SystemRegistry` and `ComponentReflection`.

**Tests:** a hand-made skeleton with two joints: sampling between poses, loop, end, speed 0 and negative speed, rotation the short way around. Pause and stopped time hold the pose. Levels save and load. Unknown names are logged once.

**Built:** `Scene/AnimationSystem.*`, `AnimatorComponent`, and `Blend` and `AnimationClip::Sample` in `Render/`. One walking soldier costs about 0.02 ms per frame on the CPU in Release.
- `Animations::Get(file)` has the skeleton too, so poses need no GPU and no loaded mesh. `Animations::Set` gives the tests animations made in code.
- What plays is in `AnimatorStateComponent`, the pose in `SkeletalPoseComponent`. Neither is saved.
- An animation shows its first pose for one frame before its time moves on.
- `Play` also has `speed` and `restart`. `Stop` comes with the fades and layers, which it is for.
- When a file changes while its animation plays, it goes on from the same time.

### 3. Skinning on the GPU (done, December 2026)
- The skin stream in `MeshRegistry`, `MeshSkinning.rshader`, and the changes in `Extract` and `Draw`.
- Skinned bounds for culling.

**Tests (`[gpu]`):** the skinned positions, read back, equal those calculated on the CPU. Two entities with one mesh have different poses. One whose bind pose is out of view, but whose pose is not, is drawn. A skinned mesh without an Animator makes no skinning pass.

**Built:** `MeshSkinning.rshader` and the "Mesh Skinning" pass of `MeshRenderer`, and `MeshRegistry::GetSkinBuffer`. Three soldiers take 0.4 ms on the GPU in Release (a laptop), once for all views.
- The skin has the same vertex offsets as the positions, in a buffer of its own that is made with the first skinned mesh.
- Clicking, framing and outlines in the editor still use the bind pose (part 7).
- The soldier's file has 24 vertices without a normal. They stay so.

### 4. Shadows (done, December 2026)
- A BLAS per animated entity, rebuilt with `PreferFastBuild`. All submeshes in one structure, if it fits the batches; else one per submesh, as today.
- Measure 1, 10 and 50 soldiers in Release with the profiler, and write the numbers in the roadmap.
- **Only if the builds are too slow:** let the RHI update a structure instead of building it (`AllowUpdate`, and a source in `BuildAccelerationStructure`), with a full build now and then. Also skip skinning and builds when the pose did not change, which needs buffers that are kept.

**Tests (`[gpu]`):** a pixel in the shadow of a raised arm is lit again when the arm is down. Everything works with `-noRaytracing`.

**Built:** "Mesh Skinned BLAS" in `MeshRenderer`, and `CommandContext::UpdateAccelerationStructure` in the RHI. The builds were too slow, so each mesh has one structure of its bind pose, and each entity has one that is updated from it. Milliseconds per frame on the GPU, in Release at 1920x1080, on a laptop with integrated graphics (Radeon 610M):

| Soldiers | Build every frame | Update every frame | Skinning | Drawing, with shadows | Whole frame, with updates |
|---|---|---|---|---|---|
| 1 | 12.2 | 0.9 | 0.1 | 10.6 | 17 |
| 10 | 122 | 9.1 | 1.0 | 36.7 | 50 |
| 50 | 608 | 43.9 | 5.0 | 88.2 | 140 |

- A soldier has 34,404 triangles, which is a lot for a crowd. The cost is per triangle, so simpler meshes are the first thing to try. Levels of detail are not in this plan.
- There is no full build now and then: an update always starts from the bind pose, so the structure does not get worse with time. Rays took as long as with full builds.
- All submeshes are in one structure, so an entity is one instance in the TLAS.
- The structure is kept while the pose stays the same. Skinning is not skipped: its buffers live for one frame, and it is cheap.
- A structure takes 5.6 MB of video memory per soldier. It is freed 60 frames after the entity is gone.

### 5. Fades and attachments (done, December 2026)
- `Play` with a fade, `JointAttachmentComponent`, and one function for "the matrix of the parent" that `TransformSystem`, its `SetWorldMatrix` and the editor's gizmo use.

**Tests:** half-way through a fade, a fade during a fade, an attached entity and its children, a joint that does not exist (the entity follows its parent), and an entity whose body is interpolated by physics.

**Built:** `AnimationParams::fade`, `JointAttachmentComponent` and `TransformSystem::GetParentMatrix`, which physics uses too.
- The animation before it plays on while it fades out. Only a fade that is interrupted goes on from a pose that stands still.
- A fade starts and ends slowly (smoothstep), and its time does not depend on the Animator's speed.
- There is no fade from the bind pose: an entity that played nothing starts at once.
- The parent of an attached entity needs an Animator. Without one there is no pose, and the entity follows the parent itself.
- The first poses are made when the level starts, because the first fixed updates come before the first frame.
- A collider on an attached entity stays where it would be without the joint, unless the entity has a body of its own.
- `Stop` comes with the layers: for the whole body it would only show the bind pose.

### 6. Layers (done, December 2026)
- The Layers field, a mask of joints per layer (made once per skeleton and joint), and `layer` in `Play`, `Stop` and `IsFinished`.
- The soldier has no animation to aim with: only Idle, Walk and Rest. Make `Aim` and a short one that does not loop, such as `Reload`, in `WW1Soldier_LowPoly.blend`, and export the FBX again.

**Tests:** the joints outside a layer are exactly those of the layer below. Half-way through a layer's fade in and out. One that does not loop fades out by itself. Two layers that overlap: the later one wins. An unknown joint name is logged once and its layer does nothing, without moving the numbers of the others. An attached entity follows a joint that a layer moves.

**Built:** `AnimatorComponent::layers`, `AnimationParams::layer` and `AnimationSystem::Stop`. The soldier has `Aim` (2 s, it loops) and `Reload` (3 s), both for a layer from `spine_01`.
- An animation that does not loop fades out in the time that its `Play` had for fading in. `IsFinished` is true from its end until the next `Play` or `Stop`, and `Play` with the same name plays it again.
- `Stop` for layer 0 goes to the bind pose. The Animator's own animation does not start again by itself.
- A joint that a layer's animation does not have keeps the pose of the layers below.
- While editing, only the Animator's own animation is seen.

**Exporting the soldier** from Blender: select the rig and its four meshes, and export an FBX with only Armature and Mesh, without leaf bones, only deform bones, smoothing `Face`, tangent space, all actions, no NLA strips, and simplify 1. Copy it to `Assets/Models` too.
- The order of the material slots can differ from one start of Blender to the next, because the exporter makes random ids. Levels name the materials in the order Gear, Rifle, Head, Uniform. The test "Skeletons from FBX files" fails if it is another one: start Blender again and export once more.

### 7. Editor and documentation (done, December 2026)
- While editing, an entity shows the first pose of its animation. A play button in Properties previews it without changing the level.
- Lists of the animations and joints there are, instead of typing names, also for the layers.
- The preview can play an animation in each layer, to see them together.
- Selection, frame and outlines use the posed bounds. Clicking tests the posed triangles, calculated on the CPU for the meshes whose bounds are hit.
- Bones as lines in the Canvas for the selected entity.
- Remote commands `animation.state` and `animation.play`, with the layer.
- The soldier in `Sandbox.level.json`, chapters in `MakingAGame.md` and `EngineMCP.md`, and the result in the roadmap.

**Try:** the level in the editor, in Sandbox and in a game made with Build Game.

**Built:** `AnimationSystem::SetPreview`, `Scene/AnimationRemote.*`, and `BoneOverlay` and the preview in Properties. `FieldHint::Animation`, `Joint` and `ParentJoint` give a text field a list to choose from, also in a game's own components.
- The preview goes on when something else is selected. It ends with its button, with Play, and with undo.
- A name that the files do not have is red in Properties, and stays.
- The Sandbox application makes its own level, so `Sandbox.level.json` is for the editor. It has a soldier who stands, and one who walks with a lamp on his rifle. What needs code, the fades and layers, can be tried with the preview or with `animation.play`.
- `editor.pick` answers what a click would select.
- Pictures in the Assets window show the bind pose.

## Risks

| Risk | What to do |
|---|---|
| FBX transforms: wrong size, turned or torn meshes | Part 1 has the tests for it, before anything is drawn. Compare with the static FBX |
| Cost of many soldiers. 50 are 1.7 million triangles to skin and build per frame | Measure in part 4. Then update structures, skip unchanged poses, and make a soldier with fewer triangles |
| Entities or levels that go away while the GPU uses their structures | Same lifetime rules as today's structures. Test destroying one while it is drawn, and Play and Stop |
| Physics colliders use the bind pose | Use a capsule for characters. The documentation says so |

## Later

In the order Paper Front is likely to need them: additive layers (aim up and down, recoil), events in animations (footsteps), root motion, levels of detail, a state machine in the editor, inverse kinematics, ragdolls.
