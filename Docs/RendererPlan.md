# RS Renderer — Implementation Plan

A renderer for the engine with its own render thread. GPU work is described as a **render graph**: passes (tasks) declare the resources they read and write and the queue they run on (graphics, async compute or copy). The graph orders them, inserts barriers and adds fences between queues. Meshes live in shared, bindless geometry buffers that are uploaded on the copy queue.

## Goals

- The game thread never records GPU commands. It hands an immutable `FrameData` to the render thread.
- Passes run on the graphics, compute or copy queue. Dependencies come from resource reads and writes, so they don't have to be written by hand.
- Barriers and fences between queues are worked out by the graph, not by the features.
- A mesh system: assets, handles, shared geometry buffers, uploads in the background, and a `MeshComponent` in the ECS.
- Debuggable: a `-singleThreadedRender` launch argument, an `r.asyncCompute` cvar, RenderDoc events and profiler scopes per pass, and a graph dump over RemoteControl.
- Only RHI types, so a Vulkan backend can be added later.

## Starting point (December 2026)

| Area | Today |
|---|---|
| Frame loop | `EngineLoop::Run` calls the app's `Tick`. Each app records with `BeginCommandContext` and calls `SwapChain::Present` on the game thread. |
| Queues | `RHI::QueueType::Graphics/Compute/Copy` exist. Fence values carry their queue type in bits 56–63. The RHI has no GPU-side wait between queues. |
| Resource state | Each resource has one tracked state (`DXGPUResource::m_UsageState`). `Transition` and `SetBindings` change it. This isn't safe with parallel recording or across queues. |
| Jobs | `Core/ThreadPool.h` is empty. |
| Meshes | `FBXLoader` returns `Mesh*` (interleaved `Vertex`). Sandbox makes a vertex buffer by hand. No component, handle or shared storage. |
| Shaders | `.rshader` + `ShaderBindings`, bindless through `ResourceDescriptorHeap`. |

## Decisions

These are the defaults this plan uses. Change them here if needed.

1. The game thread may run **one frame** ahead of the render thread.
2. Meshes use **split streams** (positions, attributes, indices) in shared buffers, read in shaders through bindless.
3. Apps keep an escape hatch: a **custom pass** with a raw `CommandContext` lambda. Built-in features use `RenderFeature`.
4. The RHI gets an **explicit-state mode** for contexts. The render graph uses it. Global state tracking stays for code that is not ported, and can be removed once everything uses the graph.

## 1. Threads and frame pipelining

```
Game thread:    [Tick N+1 → Extract N+1] ──push──►
Render thread:              [Build graph N → Record → Submit → Present N]
GPU:                                    [Frame N-1 ........]
```

- **Game thread:** input, ECS systems and ImGui building as before. At the end of the frame, *Extract* writes `FrameData` (camera, render objects, lights, a copy of the ImGui draw data, debug primitives). It is pushed into a queue with room for one frame. The game thread blocks when the queue is full.
- **Render thread:** takes `FrameData`, builds and compiles the graph, records, submits and presents. It owns the swap chain, `Device::BeginFrame` and the deferred releases.
- **GPU frames in flight:** before reusing per-frame buffers, the render thread waits on the fence of frame N−k (k = 2, configurable).
- **Game → render commands:** resize, shader hot reload, mesh/texture create and destroy, and cvar changes go through a command queue that the render thread drains at the start of each frame.
- **Lifetimes:** `FrameData` holds `Ref<>`s. GPU memory is released through a fence-keyed queue.
- **`-singleThreadedRender`:** runs the same code inline on the game thread, for debugging and determinism.

## 2. Render graph

```cpp
struct GBufferData { RGTexture albedo, depth; };

graph.AddPass<GBufferData>("GBuffer", RGQueue::Graphics,
    [&](RGBuilder& b, GBufferData& d) {
        d.albedo = b.Create("Albedo", RGTextureDesc::Target(w, h, Format::RGBA8_UNORM));
        d.depth  = b.Create("Depth",  RGTextureDesc::Depth(w, h));
        b.WriteRenderTarget(d.albedo);
        b.WriteDepth(d.depth);
        b.Read(meshes.GetPositionBuffer(), RGUsage::ShaderResource);
    },
    [=](const GBufferData& d, RGContext& ctx) { /* draws */ });

graph.AddPass<CullData>("LightCulling", RGQueue::AsyncCompute, ...);   // reads GBuffer depth
graph.AddPass<...>("Present", RGQueue::Graphics, ...).SideEffect();
```

**Building**
- Resources are handles: **transient** (created from a pool, valid for one frame) or **imported** (swap chain, history buffers, mesh buffers), with an incoming and an outgoing state.
- `b.DependsOn(pass)` covers ordering that doesn't go through a resource.
- `.SideEffect()` marks passes that must never be culled (present, readbacks, profiler resolves).

**Compiling**
1. Cull passes whose output nothing reads, unless they have side effects.
2. Topological order, keeping declaration order where the dependencies allow.
3. Walk each resource's accesses and insert transitions and UAV barriers. Recorded in the RHI's explicit-state mode.
4. Split each queue's passes into batches. A cross-queue read ends the producer's batch with a signal and starts the consumer's batch with a GPU wait. Redundant waits are dropped.
5. Compute and copy queues can't use graphics states (RT, DSV, pixel shader resource). Those transitions are moved to the graphics queue at the handoff. Vulkan ownership transfers go in the same place.
6. Transient memory: a pool keyed on the description, recycled after the frame fence. Aliasing later.

**Running:** one `CommandContext` per batch, submitted in order with the waits. Each pass gets a RenderDoc/PIX event and a profiler GPU scope.

**Queue choice:** `Graphics` by default. `AsyncCompute` falls back to graphics when `r.asyncCompute 0`. `Copy` is for in-frame copies; streaming goes through the `UploadManager`.

**Debugging:** `renderer.graph` RemoteControl command (JSON: passes, queues, resources, barriers, fences) and an ImGui window with per-pass GPU times.

**Features:** sprites, text, ImGui, meshes and later ray tracing are `RenderFeature`s with `AddPasses(RenderGraph&, const FrameData&)`.

## 3. Copy queue and uploads

`UploadManager` on the render thread: data → staging ring → copy-queue context → submit → the fence is stored on the asset. The asset is `Ready` when `IsFenceComplete` says so. Passes skip assets that aren't ready, and never stall. A pass that needs an asset this frame imports it with a wait on the copy fence.

Textures end the upload in `COMMON`/`COPY_DEST`. The graph's incoming state for imported resources handles the first transition. Mip generation is a follow-up compute pass. Small per-frame data (constants, instance data) stays on the dynamic allocator.

## 4. Mesh system

- **`MeshAsset` (CPU):** vertex streams, indices, submeshes (index range + material slot), bounds. Loaded with `FBXLoader`. Addressed by `MeshHandle` (index + generation).
- **Shared geometry buffers:** `Positions` (float3), `Attributes` (normal, uv, later tangent), `Indices` (uint32), suballocated with an offset allocator. Positions are separate so depth, shadow and BLAS passes read less. Each mesh has a `GPUMeshInfo` (offsets, counts, bounds) in a structured buffer. Shaders fetch vertices through bindless, so there are no input layouts or per-mesh vertex buffers.
- **`MeshRegistry` (render thread):** `Requested → Uploading → Ready → PendingFree`. Create and destroy come from the game thread through the command queue.
- **ECS:** `MeshComponent { MeshHandle mesh; MaterialHandle material; bool castShadows; }`, reflected for the editor and `scene_set_components`. Extract turns it plus `WorldTransformComponent` into `RenderObject`s. Instance data (world matrix, transposed for row-major shaders, mesh id, material id) is uploaded once per frame.
- **Scene handoff:** a full snapshot per frame to start with. A persistent render-side scene with dirty updates only if profiling shows the copy matters.
- **Later:** BLAS builds per mesh on async compute after the upload fence, a TLAS per frame, GPU culling and indirect draws.

## 5. Phases

| Phase | Work | Done when |
|---|---|---|
| **0. RHI prerequisites** | Cross-queue GPU wait. Explicit-state mode for contexts. Thread-safety audit (descriptor allocators, `ResourceTracker`, PSO creation, deferred release, profiler). Tests. | Contexts on different queues sync correctly under the debug layer. |
| **1. Render thread** | `Renderer`, `FrameData`, command queue, frame pacing, `-singleThreadedRender`. Present, resize and ImGui on the render thread. Existing app rendering wrapped in a legacy pass. | All apps look the same; the profiler shows the render thread; `-quitAfterFrames` stays clean. |
| **2. Render graph (graphics queue)** | Builder, compile, execute, transient pool. Port sprite, text, ImGui and present. `renderer.graph`. | No manual `Transition` in features; named passes in RenderDoc. |
| **3. Multiple queues** | Async compute and copy in the graph, cross-queue fences, queue state limits, `r.asyncCompute`, a test compute pass. | Overlap visible on the GPU timeline; same image with the cvar on and off. |
| **4. Meshes** | `MeshAsset`, `MeshRegistry`, geometry buffers, `UploadManager`, `MeshComponent`, bindless mesh `.rshader`. | Sandbox's FBX models render via `MeshComponent`; entities can be added from the editor and MCP. |
| **5. Scaling** | Job system, parallel recording, transient aliasing, GPU culling. | Driven by profiler numbers. |
| **6. Ray tracing** | BLAS/TLAS passes, inline ray tracing (RayQuery) in the RHI, ray traced shadows. | Sandbox's meshes cast ray traced shadows; GPUs without DXR still run. |

## Progress

### Phase 0 — done (2026-12-20)

- **Fence values** are RHI-defined: `RHI::MakeFenceValue/GetFenceQueue/GetFenceCounter` (queue type in bits 56–63). The DX12 queues use this encoding.
- **GPU waits between queues:** `CommandContext::AddQueueWait(fence)` (applied at the next Flush/Finish, under the queue's submit lock) and `Device::QueueWait(queue, fence)`. Waits on the own queue, on complete fences and on 0 are skipped; a wait on a value that was never submitted is logged and skipped instead of hanging the queue.
- **A real copy queue:** `QueueType::Copy` contexts now run on the D3D12 copy queue (they used to run on the direct queue).
- **Queue rules:** `RHI::GetQueueResourceStates/IsStateValidOnQueue/AdaptStateToQueue/IsStateCompatible`. Commands a queue cannot run (draws on compute, dispatches on copy, ...) are logged and skipped. Automatic transitions with states the queue cannot use are logged instead of reaching the debug layer. Shader resources on the compute queue use `NonPixelShaderResource` only.
- **Explicit state tracking:** `BeginCommandContext(name, queue, StateTracking::Explicit)`, `CommandContext::Barrier(resource, before, after)` and `RequireState`. Commands check the declared states instead of reading the global ones. The declared states are written back on submit. `SetBindings` uses `RequireState`. `SwapChain::Present` given an explicit or non-graphics context submits it and presents with its own context.
- **Thread safety:** fence completion is an atomic that only grows; CPU waits block without the shared event, so threads can wait for different values at once; debug message flushing has a lock; deferred-release callbacks run outside the lock.
- **Tests:** `UnitTests/Src/Tests/RHIQueueTests.cpp` (`[queues]`): fence encoding, queue states, copy→graphics and compute→graphics waits, explicit barriers on one and two queues, error reporting, refused commands, and 6 threads submitting to all queues.

Not covered yet: copy-queue timestamps (the profiler skips the copy queue), subresource barriers, and split barriers with explicit tracking.

### Phase 1 — done (2026-12-20)

- **`Renderer`** (`Engine/Src/Render/Renderer.*`) owns the render thread. During its frame the game thread calls `AddPass(name, lambda)` (the custom-pass escape hatch of decision 3) and `Present(texture)`. `EngineLoop` calls `SubmitFrame` after `Tick`, which builds the ImGui frame and hands the `FrameData` over. The game thread is at most one frame ahead: `SubmitFrame` waits until the previous frame is recorded.
- **Passes capture by value.** They run on the render thread while the game thread updates the next frame, so they hold `Ref<>`s and copies, never `this`. Each pass gets a RenderDoc event and a CPU and GPU profiler timer in the `Passes` group.
- **Commands:** `Enqueue(fn)` runs a function on the render thread before the passes of the frame being built. Swap chain resizes use it.
- **Render thread work:** frame pacing (waits for the fence of frame N−2), `Device::BeginFrame`, RenderDoc start/end (F10 is read on the game thread), the profiler's GPU frames (`Profiler::SetGpuFramesExternal/BeginGpuFrame/EndGpuFrame`, with a lock around the GPU frame slots), ImGui drawing and `Present`.
- **ImGui** is built on the game thread (`ImGuiRenderer::BuildFrame`) and a copy of the draw data is drawn on the render thread (`RenderFrame`). `ImDrawList` callbacks other than reset are skipped.
- **Ported:** Sandbox, Game1 and the Editor record only in passes. `SpriteRenderer::Extract` (game thread) + `Draw` (pass), and `TextRenderer::TakeRenderItems` + `Render(context, target, items)`.
- **`-singleThreadedRender`** renders inside `SubmitFrame` on the game thread.
- **Checked:** all three apps run `-quitAfterFrames 200` cleanly with the debug layer (and Sandbox with `-singleThreadedRender`); Game1 and the Editor look as before; the profiler shows a `Render` thread with `Renderer/*` and `Passes/*` scopes, and GPU results line up with their frames. Tests: `UnitTests/Src/Tests/RendererTests.cpp` (`[renderer]`).

Not done yet: a `FrameData` with camera/render objects (apps still describe their own passes), and moving resource creation (texture loads in `SpriteRenderer`, render target resizes) off the game thread. Those come with the render graph and the mesh system.

### Phase 2 — done (2026-12-20)

- **`RenderGraph`** (`Engine/Src/Render/RenderGraph.*`). The game thread builds the frame's graph with `Renderer::GetGraph()`: `AddPass<Data>(name, queue, setup, execute)` or `AddPass(name, queue, setup, execute)`. The setup runs immediately and declares accesses with `RGBuilder` (`Create`, `Read`, `Write`, `WriteRenderTarget`, `WriteDepth`, `ReadDepth`, `DependsOn`, `SideEffect`). `Read/Write(Ref<>)` imports a persistent resource. The execute function runs on the render thread with an `RGContext` (`ctx->` is the command context, `ctx.Get(handle)` the resource).
- **Compile:** dependencies come from the accesses (read after write, write after write, write after read). Passes run in the order they were added. A pass is culled unless it has a side effect, is custom, writes an imported resource, or a kept pass needs it.
- **Execute:** one context with `StateTracking::Explicit`. Before each pass, the graph records a barrier for every access whose state is not compatible, a UAV barrier for UAV after UAV, and declares the rest. Undeclared resources are reported by the RHI. Imported resources start from their tracked state and can get a final state with `SetFinalState`. Each pass gets a RenderDoc event and CPU/GPU profiler timers (`Passes/<name>`).
- **Transient resources:** `RGResourcePool` (owned by the `Renderer`) keys them on the full description (name included), hands them back after the frame is submitted, and releases those unused for 60 frames. No aliasing yet.
- **Custom passes** (decision 3): `RenderGraph::AddCustomPass`, also what `Renderer::AddPass(name, fn)` adds now. They record with automatic tracking on their own context; the graph submits the work before them and continues from the states they leave.
- **Ported:** Sandbox (its depth buffer is now transient), Game1, the Editor canvas and window clear, ImGui (a graph pass that reads every texture the draw data shows) and Present (a side-effect pass). `SpriteRenderer::DeclareReads` and `TextRenderer::DeclareReads` declare the textures a draw list uses. Features no longer call `Transition`.
- **Debugging:** the `renderer.graph` remote command (MCP `renderer_graph`) returns the next frame's graph as JSON: passes, accesses, dependencies, culling, barriers, resources.
- **Checked:** `RenderGraphTests.cpp` (`[rendergraph]`: culling, barriers with readback, pool reuse and trimming, custom pass handoff, final state, undeclared resource reported, renderer dump); the whole unit test suite passes. Sandbox, Game1 and the Editor run `-quitAfterFrames 200` with the debug layer and log no errors or warnings. A RenderDoc capture of Game1 shows the `Game1` and `Present` passes and the expected image.

Not done yet: queues other than graphics (`AsyncCompute`/`Copy` passes run on the graphics queue and log a warning once — phase 3), the ImGui window with per-pass GPU times (the profiler's `Passes` group shows them), transient aliasing, and subresource-level accesses.

### Phase 3 — done (2026-12-20)

- **Queues in the graph:** `RGQueue::AsyncCompute` passes run on the compute queue and `RGQueue::Copy` passes on the copy queue. `RGSettings` (passed to `RenderGraph::Execute`) turns either off; the `Renderer` fills it from the console variables `r.asyncCompute` and `r.copyQueue` (also `Renderer::SetGraphSettings`), snapshotted per frame on the game thread. A pass that declares a state its queue cannot use (render target on compute, shader resource on copy, ...) is reported when it is added and runs on the graphics queue.
- **Batches:** each queue has one open explicit-tracking context. A pass that needs a pass on another queue (from the dependencies) makes the producer's batch submit and the consumer's next batch wait for its fence (`AddQueueWait`); a batch with recorded work is submitted before a new wait, so the wait does not hold back unrelated work. Waits already covered by an earlier wait on the same queue are dropped.
- **States across queues:** one state per resource for the whole graph. A state change also waits for the other queues' earlier uses of that resource in the frame (read → read changes have no dependency of their own). A barrier whose before state the pass's queue cannot use (for example `ShaderResource` or `RenderTarget` before a compute pass) is recorded on the graphics queue, and the pass's queue waits for it (decision step 5 of section 2).
- **Frame edges:** when a graph has passes on other queues, it starts with an empty graphics batch that the other queues wait for, so they never overlap the previous frame's graphics work on a resource. At the end, the graphics queue waits for the other queues, so the frame's graphics fence (frame pacing, transient pool reuse) covers the whole frame. Custom passes submit every queue first and wait for them.
- **Debugging:** `renderer.graph` now has the queue each pass ran on and its batch, the queue of each barrier, the batches with their waits, and the settings. Compute passes get GPU profiler scopes; copy passes get RenderDoc events only (the profiler has no copy-queue timestamps).
- **Sandbox demo:** `Sandbox Pattern` (`Sandbox/Assets/Shaders/Pattern.rshader`, ShaderBindings) writes an animated 1024² pattern on async compute into one of two textures while `Sandbox Meshes` samples the other (written the frame before), so the queues overlap.
- **Checked:** `RenderGraphTests.cpp` (`[rendergraph][queues]`): compute → copy → graphics with readback, the same values with the queues off, the waits between batches, a RenderTarget → compute handoff recorded on graphics and the readback after it waiting for compute, and a pass with a state its queue cannot use. The whole suite passes (2008 assertions, 91 test cases). Sandbox, Game1 and the Editor run `-quitAfterFrames 200` with the debug layer and log no errors or warnings (Sandbox also with `-singleThreadedRender`). Live Sandbox: the profiler shows `Sandbox Pattern` on the compute queue (0.56 ms) inside `Sandbox Meshes` on the graphics queue (0.93 ms); with `r.asyncCompute 0` they run one after the other on graphics.

Not done yet: the pixel-identical on/off check was done in the unit test, not on the Sandbox image (its pattern is animated). Split barriers, subresource accesses, and ordering passes for more overlap (passes still run in the order they were added). The empty graphics batch at the start costs one extra submission in frames with other queues.

### Phase 4 — done (2026-12-20)

- **Mesh assets:** `Render/MeshAsset.*` holds positions (float3), attributes (`MeshAttribute`: normal, uv; 20 bytes), uint32 indices, submeshes (index range + material slot) and bounds. `MeshAsset::Load` makes the built-in meshes `@Cube`, `@Sphere` and `@Plane`, or loads an FBX file from the application's Models folder, then the engine's. FBX triangles are merged into indexed vertices (`FromTriangles`), and `Finalize` checks the streams and computes the bounds.
- **Geometry buffers:** `Render/MeshRegistry.*` (`Renderer::GetMeshes()`) puts every mesh in three shared structured buffers (`Mesh Positions`, `Mesh Attributes`, `Mesh Indices`), suballocated by `Render/RangeAllocator.*` (first fit, merging free ranges). Meshes are addressed by `MeshHandle` (index + generation). `Load(path)` caches by path and logs a failed path once. `Destroy` frees the ranges once the frames that could still draw the mesh are done on the GPU.
- **Uploads:** the registry adds a `Mesh Uploads` pass on `RGQueue::Copy` at the start of each frame's graph (in `Renderer::SubmitFrame`) that writes the queued meshes with `UpdateBuffer`, up to 64 MB a frame. A mesh made during frame N is uploaded at the start of frame N+1. Draw lists skip meshes that are not uploaded yet, and the graph makes the draws wait for the copy queue. **Deviation from section 3:** there is no `UploadManager` class or staging ring of its own. The dynamic upload allocator plus the graph's cross-queue waits already give asynchronous uploads that never stall. Texture uploads still go through the device as before.
- **Textures:** `Render/TextureCache.*` (`Renderer::GetTextures()`) loads files from the Textures folders once, for sprites and meshes (magenta when missing). Applications register their own textures under `@Name` (`SetNamed`): Sandbox's compute pattern is `@SandboxPattern`.
- **ECS:** `MeshComponent { mesh, texture, color, castShadows, visible }` is reflected as "Mesh", so it shows up in the Properties panel and in the `scene.*` commands. **Deviation:** it names the mesh and texture by path, not by `MeshHandle`/`MaterialHandle`, so levels save and load as text and MCP can set them. Materials came later, see [step 11 of the editor plan](Plans/11-lights-and-materials.md): material files, tangents, several lights with shadows, and tone mapping.
- **Drawing:** `Scene/MeshRenderer.*` extracts a `MeshDrawList` from a `Level` on the game thread (`Extract`), declares its reads in the pass (`DeclareReads`) and draws on the render thread (`Draw`), one draw per submesh. `Assets/Shaders/Mesh.rshader` fetches vertices through bindless (`indices[indexOffset + SV_VertexID] + vertexOffset`) with no input layout, and does lambert lighting plus ambient. Meshes are drawn two-sided. **Deviation:** world matrix, color and offsets are per-draw scalars in the bindings constant buffer, not a `GPUMeshInfo` / instance structured buffer. That buffer comes with GPU culling and indirect draws.
- **Sandbox:** Sword2.fbx and Suzanne.fbx are entities with `MeshComponent`s in a `Level`. The hand-built pipeline, vertex buffers and `MeshShader.hlsl` are gone. The camera uses reversed depth (`perspectiveRH_ZO(fov, aspect, far, near)`), as the engine's depth states expect.
- **Editor:** the Canvas draws meshes (depth tested in 3D) before sprites. The toolbar has **+ Mesh**, which adds a cube (`Editor::AddMeshEntity`). The Mesh field (`FieldHint::MeshPath`) has a picker that lists the built-in meshes and the FBX files.
- **Checked:** `MeshTests.cpp` (`[mesh]`): the range allocator, the built-in and FBX meshes and vertex merging, the registry (cache, generations, the copy-queue upload pass, deferred frees), the reflection, and a cube drawn through two Renderer frames with readback: not drawn in the frame it is loaded, green from the next frame on, with `Mesh Uploads` on the copy queue. The whole suite passes (5212 assertions, 96 test cases). Sandbox (also with `-singleThreadedRender`), Game1 and the Editor run `-quitAfterFrames 200` with the debug layer and log no errors or warnings. RenderDoc on Sandbox shows the two mesh draws (840 and 2904 indices) with textures and lighting. In the Editor, `scene.create_entity` with a Mesh component (Suzanne.fbx) renders in the 3D canvas.

Not done yet: materials, tangents, transparency (meshes are opaque, with no alpha blending or cutout), FBX axis conversion (Z-up models need a rotation), mesh-level bounds culling, the `GPUMeshInfo` buffer, and textures uploaded on the copy queue. The **+ Mesh** button was not clicked in a live run; it calls the same code as the MCP path.

### Phase 5 — done (2026-12-20)

Driven by a stress scene: `Sandbox.meshGrid N` fills Sandbox's level with N×N meshes (cubes, spheres and Suzannes). The numbers below are for N = 300 (90,000 meshes, about 60 million triangles), in Release.

| | Before | After |
|---|---|---|
| Recording the mesh pass (render thread) | 44 ms (one draw per mesh) | 0.1 ms (one indirect draw per batch) |
| Extract Meshes (game thread) | 15 ms | 3.7 ms |
| Transform update (game thread) | 15.6 ms | 1.9 ms |
| Frame | 47 ms (21 fps) | 16.6 ms (60 fps, vsync; the GPU's 15 ms of triangles is now the limit) |

- **Instanced, GPU-culled meshes:** `MeshRenderer::Extract` now groups meshes into batches (mesh, submesh, texture) and writes one instance per mesh (world matrix rows, color, batch). This is the per-instance buffer phase 4 put off. It adds two passes: "Mesh Instances" on the copy queue uploads the instances, batches and indirect arguments, and "Mesh Culling" on async compute (`Assets/Shaders/MeshCull.rshader`) tests each instance's world bounds against the frustum, then appends the visible ones to their batch and counts them in the batch's arguments. `Draw` makes one `DrawIndirect` per batch, and `Mesh.rshader` reads `instances[visible[firstInstance + SV_InstanceID]]`. `r.meshCulling 0` turns the frustum test off. Extract now takes the graph and returns a `shared_ptr<const MeshDrawList>`, and `Draw` takes the `RGContext`.
- **Job system:** `Core/JobSystem.*` replaces the empty `ThreadPool.h`: worker threads (hardware threads − 1), `Submit`/`Wait` with counters, and `ParallelFor` (ranges, with the calling thread helping). A waiting thread runs queued jobs, so nested jobs don't deadlock. `EngineLoop` starts it before the renderer. `-singleThreadedJobs` runs everything on the calling thread. Workers show in the profiler as "Worker N".
- **Parallel game-thread work:** `TransformSystem` updates root subtrees in parallel. A serial step adds missing `WorldTransformComponent`s, because adding changes a pool that other threads read. Extract reads the MeshComponent pool directly instead of walking the hierarchy in draw order (batching made the order irrelevant), in parallel ranges of 1024. Mesh and texture lookups share a mutex, behind a small per-range cache of names; instances are written in a deterministic order. `Registry::GetEntitiesWith` has a const overload.
- **Not done, by the numbers:** parallel recording (the render thread records a frame in about 1 ms, mostly the 1.7 ms instance copy) and transient aliasing (a frame has a few transients: one depth buffer and about 9 MB of mesh instance buffers). They go back on the list when a scene makes them show up in the profiler.
- **Changed behavior:** without a depth test (the editor's 2D view), meshes overlap batch by batch rather than in level order.
- **Checked:** `JobSystemTests.cpp` (`[jobs]`): ParallelFor covers each index once with 0, 1 and 3 workers, Submit/Wait spreads across threads, nested ParallelFor doesn't deadlock, and parallel transforms are correct, including a new entity with no world transform. `MeshTests.cpp`: the culling test reads back the indirect arguments (2 of 3 cubes drawn with culling, 3 without), and grouping 6000 meshes across ranges with a hidden layer gives the right batch counts. The whole suite passes (5332 assertions, 101 test cases). Sandbox (also with `-singleThreadedRender -singleThreadedJobs`), Game1 and the Editor run `-quitAfterFrames 200` with the debug layer and log no errors or warnings. RenderDoc shows Sandbox's models drawn with two indirect draws and the same image as in phase 4.

Not done yet: LODs or occlusion culling (the GPU time at 90,000 meshes is raw triangles), culling for shadow views, and multi-draw indirect (`ExecuteIndirect` with a count buffer) to make all batches one call.

### Phase 6 — done (2026-12-20)

- **Deviation:** inline ray tracing (`RayQuery`, DXR 1.1) instead of a DXR pipeline (state objects, shader tables). Ray queries run in ordinary `.rshader` shaders with bindless bindings and fit the render graph's passes; a pipeline can come later if a feature needs recursion or hit shaders.
- **RHI:** acceleration structures are `Buffer`s with `BufferUsage::AccelerationStructure` (`BufferDesc::AccelerationStructure(name, size)`), always in `ResourceState::AccelerationStructure` (allowed on the compute queue). Their default view is an `AccelerationStructure` view; they have no other views. `Device::GetAccelerationStructureSizes(inputs)`, `CommandContext::BuildAccelerationStructure(inputs, dest, scratch, scratchOffset)` (it adds the UAV barriers itself), `Buffer::GetGPUAddress`, `RaytracingInstance` (the 64-byte D3D12 instance desc). Capabilities: `supportsRaytracing` (tier 1.0) and `supportsInlineRaytracing` (tier 1.1). Creating an acceleration structure without ray tracing support is an error.
- **Bindings:** `RSE_ACCELERATION_STRUCTURE_BINDING(name)` ↔ `RaytracingAccelerationStructure` in an `.rshader` bindings block (the preprocessor checks both ways). An unset binding is allowed: it gets the null view, which on DXR GPUs is a real **empty TLAS** made at device creation (every ray misses). Shaders may read `CommittedInstanceID()` and other properties of the hit only inside an `if` on `CommittedStatus()`: without a hit the result is undefined (it hung a Radeon 610M), and `?:` evaluates both sides with the bundled DXC (HLSL 2018).
- **Render graph:** `RGBuilder::BuildAccelerationStructure` and `ReadAccelerationStructure` (graph buffers or imported `Ref<Buffer>`s). The AccelerationStructure state counts as both read and write.
- **Meshes:** `MeshRenderer` keeps a BLAS per mesh and submesh, built once on async compute ("Mesh BLAS Builds", up to 32 a frame, `PreferFastTrace`) from the shared geometry buffers after the mesh is uploaded, and freed 600 extracts after the mesh was last drawn. Every frame "Mesh Ray Tracing Instances" (async compute, `MeshRaytracingInstances.rshader`) turns all mesh instances (not culled, so off-screen meshes cast shadows) into TLAS instances, and "Mesh TLAS" builds the TLAS (`PreferFastBuild`).
- **Shadows:** `Mesh.rshader` with `RS_RAYTRACED_SHADOWS` traces one `RayQuery` per lit pixel towards the light (accept first hit, offset by `MeshRenderOptions::shadowBias`). That variant and the passes exist only with `supportsInlineRaytracing`; `MeshRenderOptions::raytracedShadows` and `r.raytracedShadows` turn them off. Sandbox has a floor (`@Plane`) for the shadows to fall on.
- **GPUs without DXR:** nothing ray traced is created; meshes draw without shadows. `-noRaytracing` (`DeviceDesc::disableRaytracing`) makes a DXR GPU report no support, to test that path.
- **Numbers** (`Sandbox.meshGrid 300`, 90,000 meshes, Release): TLAS build 0.58 ms and instance pass 0.06 ms on async compute; the mesh pass goes from 15.1 to about 15.8 ms with shadows (p50). Five BLASes in total (about 170 KB).
- **Checked:** `RaytracingTests.cpp` (`[raytracing]`): buffer and view validation, the preprocessor's type checks, and rays against a two-instance TLAS read back on the GPU (automatic and explicit state tracking, an empty TLAS, no structure bound); the tests skip without DXR. The whole suite passes (5624 assertions, 104 test cases). Sandbox, Game1 and the Editor run `-quitAfterFrames 200` with the debug layer and log no errors or warnings, with and without `-noRaytracing`. Live Sandbox shows shadows on the floor that go away with `r.raytracedShadows 0`, and `renderer_graph` shows no ray tracing passes with `-noRaytracing`.

Not done yet: a DXR pipeline (state objects), BLAS compaction, alpha-tested shadows (everything is opaque), soft shadows, ray traced reflections or AO, and a RenderDoc check of the ray tracing passes. Refit came with [animated meshes](Plans/18-skeletal-animation.md).
