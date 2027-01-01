# 03 Assets, scenes and export

## 1. A game project

```
my_game/
  project.json          name, version, start scene, input map, settings
  assets/
    models/crate.glb
    models/crate.glb.meta     asset ID and import settings
    environments/studio.hdr
    audio/  fonts/  materials/  prefabs/  scripts/
  scenes/main.scene.json
  .moengine/            import cache, logs, recovery; not committed
```

Everything outside `.moengine/` belongs in version control. The cache can be deleted at any time.

`project.json` needs only `format` and `name`. Unknown fields are refused, so spelling mistakes are found.

```json
{
  "format": "moengine.project",
  "name": "Tetris",
  "version": "1.0.0",
  "start_scene": "scenes/main.scene.json",
  "input": { "actions": { "jump": ["Space", "GamepadA"] } },
  "physics": {
    "gravity": [0, -9.81, 0],
    "layers": ["player", "enemy"],
    "no_collision": [["enemy", "enemy"]]
  },
  "window": { "size": [1280, 720], "fullscreen": false },
  "export": {
    "icon": "icon.png",
    "identifier": "com.example.tetris",
    "always_include": ["audio/steps"]
  }
}
```

Scenes have no asset ID; they are loaded by path.

## 2. Asset pipeline

```
source file + .meta  ──import──▶  cooked file in cache  ──load──▶  runtime asset
```

- Each source file gets a `.meta` file holding a permanent `AssetId`. References use the ID, so files can be moved and renamed. In JSON, the path is stored beside the ID for readability and is only a hint.
- The cache key is a hash of source bytes, import settings, importer version and dependencies. A changed input causes a re-import; nothing else does.
- A cooked file starts with a type, a version and a hash of its content. Damage is noticed on load, and in the editor leads to a new import.
- Cache files are written to a temporary name and renamed, so an interrupted import never leaves a damaged file. Results are named by their content, and a record per source file, written last, lists them. An interrupted import therefore never mixes old and new results.
- If a file was copied together with its `.meta` file, the copy gets a new ID, with a warning. A damaged `.meta` file, for example after a merge conflict, is reported and never replaced, because its ID would be lost.
- In the editor, changed files are detected and re-imported while running. If the import fails, the previous version stays in use.
  - `AssetWatcher` compares the size and time of all files twice a second. Notifications from the operating system would work differently everywhere, can get lost, and are missing on network drives.
  - A file is imported once it has stayed the same between two looks, so half-written files are not read.
  - Imports run in a job. Their results appear in one step between two frames.
  - Files whose size and time are unchanged are not read again while the editor runs.
- At runtime, `AssetCache<T>` reads and decodes files in jobs. It returns an `AssetHandle<T>`, a counted reference with a state: loading, ready or failed. An asset never changes; a new version is a new asset, so its users can switch when it suits them.
- The renderer uploads finished assets between two frames, up to 32 MB in each, so that the picture does not stutter. Until an asset is ready, its previous version is drawn. If there is none, meshes are left out, materials are gray, and the environment stays as it was. A material counts as ready once its textures are.
- What the renderer has loaded stays in GPU memory, so that going back to a scene is fast. Deleted assets, and those that cannot be loaded, are removed once nothing has used them for 60 frames.
- `AssetStore` finds assets by path for scripts. The ending can be left out if only one file fits. What `Assets.preload` has read stays in memory for the current scene and the next one, so a level can load what the following level needs.
- `Renderer::Preload` waits for everything in a scene, for loading levels. `Renderer::RenderImage` always waits, so that images do not depend on timing.

| Asset | Source | Cooked form |
|---|---|---|
| Mesh | glTF or `.mesh.json` | Vertex and index buffers, submeshes, bounds, collision data |
| Texture | PNG, JPEG | RGBA8 with mips; sRGB or linear by use |
| Environment | `.hdr` | Outputs in 02 §6 |
| Material | `.material.json` or glTF | Parameters and texture IDs |
| Prefab, scene | JSON | The same JSON. Packages compress it, so a binary encoding would save little |
| Script | `.lua` | Original bytes, syntax checked |
| Audio | WAV, FLAC, MP3, OGG | Original bytes, validated. `.sound.json` becomes WAV |
| Font | TTF, OTF | Original bytes, validated |

**Made in the editor:** materials, meshes and sounds can be JSON files with the fields of `Material`, `Shape` (a box, sphere, cylinder, cone, capsule, plane or ring) or `Sound` (tones and noise). An agent has no other program for making assets, and without these a new project would have nothing to show or play. `made_files.h` lists the kinds.

**Textures** have the settings `usage` (`color`, `data` or `normal`), `max_size` and `mipmaps`. Colors are averaged as light and weighted by alpha; normals keep the length 1. Images above 16384 pixels per side or 67 million in total are refused. PNG checksums are verified, because stb_image ignores them.

miniaudio needs an additional decoder (`stb_vorbis`) for OGG, which is pinned with the other dependencies. GPU texture compression (BC7 and BC5) is planned after 1.0; the cooked header already has a format field for it.

Scripts ship as source because Lua bytecode can crash the VM if tampered with. Loading bytecode is disabled.

## 3. glTF import

Supports glTF 2.0 `.gltf` and `.glb`.

| Feature | Support |
|---|---|
| Node hierarchy, instanced meshes | Becomes a prefab |
| Triangles, strips, fans; 8, 16, 32-bit indices | Converted to triangle lists |
| Positions, normals, tangents, two UV sets, vertex color | Yes |
| Missing normals or tangents | Flat normals per the glTF specification; tangents from MikkTSpace |
| Metallic-roughness materials, all alpha modes | Yes |
| `KHR_texture_transform`, `KHR_materials_emissive_strength`, `KHR_materials_unlit`, `KHR_lights_punctual`, `KHR_mesh_quantization` | Yes |
| Sparse accessors, external and embedded buffers | Yes |
| Skins, animation, morph targets | Import continues with a warning; skins and animation follow in 1.1 |
| Draco, meshopt, KTX2 | Clear error if required by the file |

- The result is one prefab with the nodes of the default scene, plus mesh, material and texture assets. The prefab has the ID of the source file. The other IDs derive from it and the item's name, such as `mesh/Crate`, so exporting again from Blender keeps references intact as long as names stay. The item's index is added only where names are missing or repeated.
- An image becomes one texture for each way it is used (color, data, normal), because each is stored differently.
- Mirrored nodes keep their negative scale. The renderer turns the winding around when it draws them, because the same mesh can also be used without mirroring.
- Lights without a range get the distance where 0.01 lux are left.
- Import settings: `scale`, `lights` and `max_texture_size`. Collider generation (none, box, convex, mesh) comes with physics in M5.
- Buffers and images must be files in the project or embedded; web addresses are refused. The data of all meshes in a file is limited, because a tiny file can ask for any amount.
- Importers return a report with warnings, visible in the editor and to agents.

## 4. HDRIs

`.hdr` files (Radiance) are decoded by our own code, because stb_image fills in black where a file was cut off. They must be twice as wide as high. The result is described in [02 §6](02-renderer.md).

From M6, the editor can fetch HDRIs by Poly Haven name through their public API at a chosen resolution (default 2K), verify the published checksum, and save the file to the project with its source URL and license. This happens only on request. Their API is free for any purpose, but wants a `User-Agent` with the name of the program, and a "Powered by Poly Haven" credit where it is used. The download runs the `curl` of the operating system, without a shell and with fixed arguments: only https, no redirections, limits for size and time. So the engine needs no library for TLS. Tests use a small HDRI stored in the repository, never the network.

## 5. Scene and prefab files

```json
{
  "format": "moengine.scene",
  "version": 1,
  "entities": [
    {
      "id": "6f1c0f0e-5f0a-4b43-9d3b-0b9a3f2d7c11",
      "name": "Crate",
      "parent": null,
      "components": {
        "Transform": { "position": [0, 2, 0] },
        "MeshRenderer": { "mesh": { "id": "b7…", "path": "models/crate.glb#Crate" } },
        "RigidBody": { "type": "dynamic", "mass": 10 },
        "BoxCollider": { "size": [1, 1, 1] }
      }
    }
  ]
}
```

- Fields equal to their defaults are left out. Key order and number formatting are fixed, so saving an unchanged scene produces an identical file.
- Each component type has a version. Those other than 1 are listed once per file: `"component_versions": { "RigidBody": 2 }`. Registered migrations upgrade old data on load. A file from a newer engine is refused, not half-loaded.
- `name` and `tags` are stored beside the ID and not as a component. Entities are written parents first, in the order of the hierarchy, but may be read in any order.
- A reference to an entity that no longer exists is kept, with a warning.
- Unknown components are kept and written back, with a warning, so opening a project in the wrong version doesn't destroy data.
- Saving writes a temporary file and renames it. While there are unsaved changes, the editor also keeps a recovery copy in `.moengine/recovery/`, which is at most two minutes old. It is written again when the GPU is lost or when an agent disconnects, and deleted once the scene is saved or the changes are discarded. What is left from before is offered when the project is opened, and agents find it with `scene.state`.

**Prefabs** use the same format, with `"format": "moengine.prefab"` and a single root. An instance in a scene stores the prefab and what differs from it:

```json
{
  "id": "…", "name": "Tank 2", "parent": null,
  "prefab": { "id": "…", "path": "prefabs/tank" },
  "components": { "Transform": { "position": [4, 0, 0] } },
  "removed_components": ["AudioSource"],
  "overrides": {
    "<ID in the prefab>": { "name": "…", "tags": [], "components": {}, "removed_components": [] }
  },
  "removed": ["<ID in the prefab>"]
}
```

- `components` and `removed_components` of the instance itself apply to the root of the prefab. Only changed fields are listed.
- The differences are found when saving, by comparing the instance with its prefab. A field set to the value that the prefab has is therefore not an override.
- An entity's ID in an instance is calculated from the ID of the instance and its ID in the prefab. References to it stay valid without storing it.
- Entities added below a part of an instance are ordinary entities in the file, with the instance as `parent` and the part as `parent_in_prefab`.
- Parts of an instance cannot get another parent until the instance is unpacked, which turns it into ordinary entities.
- Editing a prefab updates every instance except where it is overridden. The editor does this by saving and loading the scene in memory.
- Prefabs can be nested up to 16 levels, with at most 100,000 entities each and 1,000,000 in a scene. Cycles are rejected. All parts of nested prefabs belong to the outermost instance.
- **Nothing is lost if a prefab is missing or invalid:** the instance then consists of its root, and everything the file says about it is written back. The same applies to overrides of entities that the prefab no longer has. Changes made to such a root, other than its name and parent, are not saved.
- `.prefab.json` files are checked when they are imported. Prefabs inside them are not read then, since they can change later.
- At runtime, spawning clones an already prepared prefab. Entity references inside it are redirected to the new copies.

## 6. Exporting a game

`moengine-editor export --project my_game --platform macos-arm64 --out dist/`, or the same through the UI or an agent.

1. **Validate:** missing references, script syntax, start scene, unsaved changes. Any error stops the export.
2. **Collect:** the start scene, `always_include` from `project.json`, and everything reachable from them.
   - Scenes, prefabs and materials refer to assets by ID.
   - Scripts refer to assets and scenes by path. Each string literal that is a path counts, also in properties of scripts in scenes. Scripts may make up paths at runtime, so a literal with a `/` that only begins some paths, such as `"audio/step" .. n` or `"audio/step%d.wav"`, includes all of them.
   - This cannot find everything. The result lists what was left out, so that a person or an agent can add it to `always_include`. Without that list, the mistake would only show when a player gets that far.
3. **Assemble** the prebuilt player for the platform, with name and version.
4. **Pack** scenes and cooked assets into `game.mopak`, and everything into an archive.
5. **Smoke test** when exporting for the current platform: run the result headless for 120 frames, draw one picture if there is a GPU, and require that no error is logged.
6. **Replace** the last export. Until then, everything happens in a temporary directory, so a failed export leaves the last one alone. The last one is only deleted when the new one is in its place. On Windows, virus scanners keep new programs open for a moment, so this waits for up to 10 seconds. A directory that no export has made is never replaced.

| Platform | Output |
|---|---|
| Windows x64 | Folder and `.zip`: renamed player `.exe` with icon and version, `game.mopak`, notices |
| Linux x64 | Folder and `.tar.gz`; built on an older distribution for broad glibc compatibility |
| macOS arm64 (Apple Silicon) | `.app` with MoltenVK bundled; ad hoc signed, or Developer ID signed and notarized when credentials are set |

- Player binaries for all platforms are built by CI and installed as **export templates**, so one computer can export for all three. macOS signing and notarization still require a Mac.
- Games need nothing but the system and a graphics driver. The C++ runtime is a part of the player on Windows and Linux. The player for Linux is built on Ubuntu 22.04, so it needs glibc 2.35 or newer.
- The project's icon (a PNG file) becomes an `.icns` file, a resource of the `.exe`, a `.png` beside the Linux program, and a texture in the package for the window. Our own code writes the icon, the version information and the manifest into the `.exe`, so this works on any system. The manifest makes Windows use UTF-8 and the real resolution of the display.
- **Signing** is a parameter of each export, not a setting of the project, because certificates belong to a person and a computer. Secrets stay in the keychain of macOS or the certificate store of Windows; the editor only gets names. It uses `codesign` and `notarytool` on a Mac, and PowerShell on Windows.
- Without a certificate, a Mac still signs the app ad hoc. An app that was exported elsewhere has no valid signature, and the export warns of that.
- The program in an app has a plain ASCII name if the game's has other letters. Otherwise `codesign` makes a signature that is not valid.
- Windows and Linux players need the user's GPU driver to provide Vulkan 1.3. If it doesn't, the player shows a message saying so.
- A template is a directory named like its platform, with the player, what it needs, and a `template.json` with the version of the engine, which must be that of the editor. Building the editor also makes the template for the current platform.
- The player links only the `moengine` library. A test looks for texts of the editor, ImGui, importers and MCP in it, and fails if it finds any.
- Exports are reproducible: same inputs, same bytes of the package and the archive. Archives have no times in them.
- ZIP files end at 4 GB. Larger games have to be distributed as the directory.
- Players start games without arguments. `--frames N`, `--headless` and `--log FILE` exist for tests, which never touch saved data.
- If a game cannot start, the player shows a message of the operating system and writes `logs/game.log` into the user's directory.

**Package format.** Header (magic, version, place and hash of the index), the files, each compressed with zstd if that makes it smaller, and an index with the name, place, sizes, compression and hash of each file. The index is at the end, so that files can be written as they come. It is checked at start and each file when read. Damage produces a clear error. This detects corruption; it is not copy protection or encryption.

- Files are `project.json`, `assets.json` with the ID and path of each asset, `assets/<ID>` for cooked assets, and `files/<path>` for scenes.
- A file has at most 1 GB before compression, so a malicious package cannot ask for more.

**User data** goes to the platform's standard place (`%APPDATA%`, `~/Library/Application Support`, `$XDG_DATA_HOME`), in a directory named like the game, never beside the executable. `Save` writes `save.json` there, at most once a second and when the game ends. A damaged file is kept as `save.damaged.json`, and the game starts with empty data and an error in the log. A file that cannot be read at all is never replaced.
