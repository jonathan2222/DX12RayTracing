# Step 11: Lights and Materials — Implementation Plan

Step 11 of the [game editor roadmap](../GameEditorPlan.md#11-lights-and-materials). A scene is lit and given its look in the editor. The renderer it builds on is described in the [renderer plan](../RendererPlan.md).

**Done when:** a level's lights and materials are edited live in the Canvas and look the same in the player.

## Scope

| In this step | Not in this step |
|---|---|
| Directional, point and spot lights | Area lights, light textures |
| Ambient light from the sky and the ground, and exposure, per level | A sky that is seen or reflected, baked light |
| Materials: base color, metallic, roughness, normal, emissive, with textures | Transparent and cut-out materials, custom shaders |
| A material per submesh, also from FBX files | Importing the materials of FBX files |
| Ray traced shadows for every light | Shadow maps for GPUs without inline ray tracing. Soft shadows |
| HDR and tone mapping for meshes | Bloom, automatic exposure |
| Mip levels for the textures of meshes | Compressed textures |
| | Lit sprites |

## Decisions

**Forward shading, one list of lights per view.** The lights whose range reaches into the view are found on the CPU, at most 64 per view, nearest first. Each pixel loops over them and skips those that do not reach it. Clustering can be added later without changing components or materials: only how a pixel finds its lights changes.

**Shadows are ray traced, for every light that casts them.** The scene structure already exists, so another light costs a ray per lit pixel and no maps to manage. GPUs without inline ray tracing draw no shadows, as today.

**Only meshes are HDR.** They are drawn into a 16 bit float target, tone mapped, and then sprites and text are drawn on top as before. The camera's clear color is not tone mapped, and a view without meshes skips the target. So 2D games look exactly as they did and pay nothing.

- Lighting is calculated in linear space. Colors and color textures are sRGB, as picked.
- The tone mapping is Khronos PBR Neutral: it leaves colors as they were picked until they get bright.

**Light does not depend on the size of the world.** A unit is a meter for physics, but levels with 100 units per object exist too. So a point light's brightness falls with the distance divided by its range, not with the distance in meters. Intensity 1 lights a white surface fully.

**A level without lights gets a default sun,** so existing levels stay lit. One light of any kind turns it off, also while that light is hidden or off.

**Materials are files,** `<name>.material.json` in the `Materials` asset folder (the application's, then the engine's). A change is used at once everywhere, and saved.

**How a mesh finds its look:**

| The Mesh component has | What is drawn |
|---|---|
| No materials | A plain material with its texture, as before |
| Materials | One per material slot of the mesh. If the list is shorter, its last one is used for the rest |
| An empty entry | The plain material for that slot |

Its color is multiplied in every case, so it can tint one entity without a material of its own.

**Fields are described once.** Materials and the level's lighting use the descriptions components use (`ComponentReflection`), without being components. That gives them files, remote commands and widgets.

## Data

- `LightComponent`: type, color, intensity, range, inner and outer angle, cast shadows, enabled. It shines along -Z, as a camera looks.
- `LightingSettings` in `LevelSettings`: sky color, ground color, ambient intensity, exposure.
- `Material`: base color and texture, metallic, roughness and their texture (roughness in green, metallic in blue, as in glTF), normal texture and strength, emissive color, intensity and texture, tiling.
- `MeshComponent::materials`.
- `MeshAttribute` gets a tangent, made in `MeshAsset::Finalize`.

Normal maps have green pointing up (OpenGL).

## Rendering

1. `CollectLighting(level)` turns components into `SceneLight`s, and `SelectLights` picks those of a view.
2. `MeshRenderer::Extract` makes a batch per mesh, submesh and material, and uploads the lights of each view.
3. `Mesh.rshader`: GGX specular, Lambert diffuse, ambient light from the sky and ground colors for both.
4. `SceneRenderer` draws the meshes into the HDR target, then `Tonemap.rshader`, sprites and text into the picture.

## Editor

- **Add Light** in the Hierarchy and Canvas menus. Icons in the Canvas, with the range, cone or direction of the selected light.
- **Properties → Level**: ambient light and exposure.
- **Materials window**: choose, create and edit. Changes show at once, and can be undone.
- A button next to a material field opens it there.
- Remote commands: `material.list`, `material.get`, `material.set`, `material.reload`, and lighting in `scene.update_level`.

## Tests

- Tangents, FBX material slots.
- Materials: round trip, defaults, bad files, live changes.
- Lighting settings and lights in level files. Selection of lights, and the default sun.
- On the GPU: each kind of light, range and cone, shadows from two lights, metallic and emissive, a normal map, a material per submesh, clear color and sprites unchanged.
- The test level `Assets/Levels/Lights.level.json`, in the editor.
