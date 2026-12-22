# Step 14: Asset browser

Part of the [game editor roadmap](../GameEditorPlan.md#14-asset-browser).

**Done when:** a level can be built without typing a file name, and renaming an asset breaks nothing.

## Today

An asset is named by its path in the folder of its kind: `"Texture": "Circle.png"` is a file in `Textures/`, of the project or else of the engine. Fields have a list to pick from. Files are added, renamed and deleted in Explorer, and nothing follows. The editor reads a texture, mesh or font once and never again.

## Decisions

**1. Assets keep their file names; a rename updates everything that uses them.** Ids in sidecar files would need a file next to every asset, and break when someone copies or renames one without it. Names stay readable in levels and in code. The price: renaming in Explorer still breaks references. Rename in the browser instead.

**2. References are found through the component descriptions.** `ComponentReflection` knows which fields name an asset and of what kind. Searched and changed:

- every level, prefab and material of the project, and the project file's start level
- the open level with its unsaved changes, and every step of the undo history
- the recent levels

In components that this build does not know, a text is a reference if it is exactly the asset's name: the extension tells the kind. Names in C++ code are not found.

**3. A rename succeeds as a whole or not at all.** Every file is read before anything changes. If one cannot be written, those already written get their old content and the asset its old name. A rename is not a step of the undo history: rename it back.

**4. Deleting shows what uses the asset first,** and moves it to the recycle bin.

**5. The engine's assets can be used but not changed.** Other projects use them too. An asset cannot get a name that the engine already has, since it would hide the engine's.

**6. Imported files are copied as they are.** PNG, FBX and MP3 are what the engine reads today, and the project's files are small. Whether a built game needs faster formats is for step 16, which can convert when it packs, with the same names.

**7. Thumbnails are made while the editor runs, and kept in memory.** Textures are scaled down on a worker thread. Meshes, materials, prefabs, levels and fonts are drawn by a `SceneRenderer` of their own, one at a time. Only what is visible in the window gets one. If that is ever too slow, they can be written to the project's temporary folder.

**8. The editor looks at the asset folders twice a second,** on a worker thread, instead of using `FileWatcher`: that one does not report files that are removed. The same scan is the list the browser shows. A change counts when the file is the same in two scans, so half written files are not read.

**9. What changed is loaded again, but nothing the user did is lost.** Prefabs and levels wait while a level plays or the user is dragging something. A material or prefab whose file says what the editor already has is left alone: that is the editor's own save. The open level is loaded again only if it has no unsaved changes; otherwise there is a warning.

**10. What dropping does:**

| Asset | On the Canvas or in the Hierarchy |
|---|---|
| Texture | A sprite with the shape of the picture. In the UI view an image. |
| Mesh | An entity with it, as large as a new sprite |
| Prefab | An instance |
| Material | The mesh under the mouse gets it |
| Sound | An entity that plays it |
| Font | A text with it |
| Level | Opens it |

On a field of its kind, the field gets it. An entity dragged into the browser becomes a prefab.

## Work

1. `Assets/AssetLibrary.*` in the engine: kinds and their folders (moved out of `FieldWidgets`), the scan, and what changed.
2. `Assets/AssetReferences.*`: find and rename references in a document. `Assets/AssetFiles.*`: find uses, move, delete, import, new folder.
3. Reload one file in `TextureCache`, `MeshRegistry`, `FontCache`, `Materials` and the CPU meshes of colliders and picking.
4. `SceneManager::RenameAssets` and the same for `EditorHistory`, the Materials window and the recent levels.
5. Editor: `AssetThumbnails`, the Assets window, drops on the Canvas, the Hierarchy and fields. Files dropped from Explorer reach it through `Display`.
6. Remote commands `asset.list`, `asset.uses`, `asset.move`, `asset.delete`, `asset.import`, `editor.place_asset` and `editor.show_asset`.
7. Tests: references in every kind of file, overrides of prefabs, unknown components, folders, failures that are rolled back, imports, changes that the scan reports, reloading.

## Not in this step

Selecting several assets, undoing a rename, settings per imported file, conversion, thumbnails on disk, sound waveforms, finding names in C++ code.
