# 01 Architecture

## 1. Modules

Dependencies point downward only. CI fails if a module includes a header from a layer above it.

```
 moengine-editor (exe)            moengine-player (exe)
        │                                 │
 editor_ui (static lib)                   │
   the window                             │
 editor (static lib)                      │
   commands, MCP, cook, export            │
        └───────────────┬─────────────────┘
                        ▼
 moengine (static lib), made of:
   runtime    main loop, project settings, system order, the player
   script     Lua VM, bindings
   renderer   physics   audio   ui
   assets     handles, loading, cooked formats, packages
   scene      entities, components, prefabs, serialization
   reflect    type and function registries
   platform   window, input, standard folders, processes
   core       logging, errors, math, IDs, jobs, JSON, sandboxed file access
```

- `renderer`, `physics`, `audio` and `ui` do not depend on each other. `runtime` connects them.
- Importers (glTF, HDRI, image decoding) live in `editor`. The player reads only cooked data, which keeps source-format parsers out of shipped games.
- GLFW, NVRHI, Jolt, EnTT, miniaudio and Lua types do not appear in public headers of other modules.

## 2. Repository and build

```
CMakeLists.txt  CMakePresets.json  AGENTS.md  THIRD_PARTY_NOTICES.md
cmake/          dependency pins, warnings, sanitizers, shader compilation
engine/<module>/{include/moengine/<module>/, src/, tests/}
editor/{include/, src/, tests/}
editor_ui/{include/, src/, tests/}
apps/{editor,player}/
shaders/
tests/{integration,golden,projects/feature_showcase}/
tools/          lint, layer check, dependency and license checks
docs/{design,reference}/      reference/ is generated
.agents/skills/
```

- CMake 3.25+, Ninja, presets for `debug`, `release`, `asan`, `tsan` and `coverage` on each platform.
- Compilers: MSVC 2022, Clang 17+, GCC 13+, current Apple clang. Warnings are errors in our code, not in third-party code.
- Dependencies are listed in `cmake/dependencies.json` and fetched as archives pinned by **commit hash and SHA-256**. Setting `FETCHCONTENT_SOURCE_DIR_*` allows offline builds.
- All dependencies are built from source in the same CMake configuration as the engine: same C++ standard, compiler and runtime. The macOS check showed why. A program compiled by hand against a separately built NVRHI crashed while creating the device, calling the wrong Vulkan function, which suggests the two disagreed on a structure layout. Building both together fixed it.

### Dependencies

| Library | Version | Used by | Purpose |
|---|---|---|---|
| GLFW | 3.5.1 | platform | Window, input |
| NVRHI | commit `648f745` | renderer | Graphics API layer (publishes no releases) |
| Vulkan-Headers | 1.4.352 | renderer | Version NVRHI expects |
| MoltenVK | 1.4.2 | renderer, macOS | Vulkan on Metal |
| Slang | 2026.24.2 | build; later the editor | Shader compiler, prebuilt binary, checksum verified |
| glm | 1.0.3 | core | Math |
| EnTT | 3.16.0 | scene | Entity storage. 4.0.0 has just been released; revisit after 1.0 |
| Jolt Physics | 5.7.0 | physics | Physics. Built for any x86-64 processor since 2009 (SSE4.2), so that older ones can run games |
| miniaudio | 0.11.26 | audio | Audio |
| Lua | 5.4.9 | script | Scripting. 5.4 over 5.5 for maturity |
| nlohmann/json | 3.12.0 | core, editor | JSON |
| xxHash | 0.8.4 | assets | Content hashing |
| zstd | 1.6.0 | assets | Compression of exported packages |
| FreeType | 2.15.0 | ui | Font rasterization. Built without compressed, variable and colored fonts and without hinting. FTL license, which needs a credit in the notices. Replaced stb_truetype before 1.0, which does no checks and so cannot be given fonts of strangers |
| Roboto | 2.138 | ui | The default font. Apache-2.0, unlike most free fonts, whose license (OFL) we have not allowed |
| fastgltf | 1.0.3 | editor | glTF parsing |
| simdjson, simdutf | 5.3.0, 9.3.3 | editor | Needed by fastgltf |
| stb_image | commit `2186693` | editor | PNG and JPEG decoding |
| MikkTSpace | commit `3e895b4` | editor | Tangents. Built with a fix for an undefined shift, see `cmake/Dependencies.cmake` |
| Dear ImGui (docking) | 1.93.1 | editor_ui | Editor UI |
| ImGuizmo | commit `5b473bc` | editor_ui | Gizmos |
| GoogleTest | 1.18.0 | tests | Tests |

Every dependency must have a license that allows commercial closed-source distribution. A CI script regenerates `THIRD_PARTY_NOTICES.md` and fails if it differs.

## 3. Conventions

- Right-handed, **+Y up**, **−Z forward**, meters, kilograms, seconds, radians. The editor and Lua display and accept Euler angles in degrees; storage is quaternions.
- glTF assets face +Z by specification. They are imported unrotated, so a model's front faces +Z. `look_at` has an option for this.
- Column-major matrices, `clip = proj * view * world * position`.
- Reversed depth (near = 1, far = 0) in 32-bit float for precision at distance.
- Colors are linear in memory; color pickers and `Color.from_hex` convert from sRGB.

## 4. Main loop

`Engine` owns the scene and a list of `System`s, such as physics and rendering. There are no singletons; dependencies are passed to constructors, so tests can create several engines in one process. `Game` puts all parts together: input, scripts, physics, audio, UI, save data and assets. The player and the editor run the same `Game`; for tests and agents it needs neither a window, a GPU nor an audio device.

```cpp
class System {
 public:
  virtual void SceneChanged(Scene& scene);                          // At first, and with each new scene.
  virtual Status FixedUpdate(Scene& scene);                         // Each 1/60 s.
  virtual Status Update(Scene& scene, const FrameTime& time);       // Each frame.
  virtual Status Present(const Scene& scene, float interpolation);  // Draws it.
};

class Engine {
 public:
  void AddSystem(std::unique_ptr<System> system);
  // Advances by real elapsed time (player) or by exact steps (tests, agents).
  Status Tick(Duration real_delta);
  Status Step(int count);
};
```

Systems run in the order in which they were added. An error from a system ends the tick, so it is only for what makes it impossible to continue; a script error is logged instead.

One `Tick`:

1. Poll the window and collect input.
2. Run zero or more **fixed steps** of 1/60 s. In each: input edges for this step → Lua `on_fixed_update` → physics → copy body poses to transforms → contact callbacks → apply queued spawns and destroys.
3. Lua `on_update(dt)`, then timers.
4. Apply queued spawns and destroys.
5. Update world transforms.
6. Update audio listener and sources.
7. Copy visible state into a `RenderScene`, render and present.

Rules:

- At most 5 fixed steps per tick. Excess time is dropped and logged, so a slow frame cannot snowball.
- Rendering interpolates physics poses between the last two steps, so it is at most one step late but smooth at any frame rate. Only where things are drawn changes, not the scene. The shift is relative to the current transform, so what the game changed since the step, such as a direction of view, shows at once. `Step(n)` draws exactly the current state.
- `InputSystem` comes first. The player passes events of the window to `Input` between ticks.
- `PhysicsSystem` has one `PhysicsWorld` per scene. `RenderSystem` gets a function to draw with, so tests need no GPU.
- A button press reaches exactly one fixed step, even when a tick has none or several.
- Time is kept as a whole number of 1/60 ns, so steps never drift, however long a game runs.
- `Time.scale` makes the game slower or faster, from 0 to 10. A fixed step always stays 1/60 s; only the number of steps per frame changes. The limit of steps per tick grows with it. Systems also get the unscaled time, which audio uses, so sounds end while a game is paused.
- `Scene.load` reads the new scene when it is called, so mistakes are reported at that line. The scenes are swapped after the frame.
- `Step(n)` runs n frames of one fixed step each and uses no wall-clock time. It waits for assets that load in the background, so that they are ready in the same frame each time. Random numbers in scripts come from our own generator, which is the same on all platforms. Same build, same inputs and same seed give the same state, which tests rely on. Bit-identical results *across platforms* are not promised.

## 5. Scene and entities

```cpp
class Scene {
 public:
  Entity Create(std::string_view name, Entity parent = kNullEntity);
  void Destroy(Entity entity);
  void QueueDestroy(Entity entity);    // While systems are running.
  bool IsAlive(Entity entity) const;
  StatusOr<Entity> FindById(EntityId id) const;
  Status SetParent(Entity entity, Entity parent, Keep keep = Keep::kLocal);
  const Mat4& WorldMatrix(Entity entity) const;

  template <typename T> const T* TryGet(Entity entity) const;
  template <typename T> void Set(Entity entity, T value);
  template <typename T, typename F> void Edit(Entity entity, F&& edit);
  template <typename... Ts, typename F> void ForEach(F&& visit) const;

  // The same for types known only at run time, with JSON values.
  Status SetComponent(Entity entity, const StructInfo& type, const Json& fields);
};
```

- `Entity` is a 64-bit runtime handle with a 32-bit generation counter, so stale handles are detected. EnTT's default of 12 bits would repeat after 4096 reuses. `EntityId` is a random 128-bit ID stored in files; it never changes when entities are reordered or renamed.
- Every entity has `Name`, `Transform` and a place in the hierarchy. Everything else is optional.
- `Transform` stores local position, rotation and scale. World matrices are cached and recomputed only for changed subtrees. Reparenting that would form a cycle returns an error.
- Destroying a parent destroys its children.
- Components are read through `const` access and changed only through `Set`, `Edit` and `SetComponent`. That is how `Scene` knows which cached world matrices are outdated. `Scene::version()` changes with every change, so that a system such as physics knows when to compare its own objects with the components again.
- Creating entities is always allowed, and a new handle is valid at once; `on_start` runs at the apply points in §4. Destruction requested while systems run is queued until then.
- Components are plain data. Behavior lives in systems. Runtime objects such as Jolt bodies are kept in maps owned by their system, never in components, so scenes can be copied and compared.

## 6. Reflection

Each component registers itself once with ordinary C++, no macros or code generation:

```cpp
void RegisterPointLight(TypeRegistry& registry) {
  registry.Component<PointLight>("PointLight", /*version=*/1)
      .Doc("Emits light in all directions.")
      .Field("color", &PointLight::color).Doc("Linear RGB.")
      .Field("intensity", &PointLight::intensity).Range(0, 1e6).Unit("cd")
      .Field("range", &PointLight::range).Range(0.01, 1000).Unit("m")
      .Field("cast_shadows", &PointLight::cast_shadows);
}
```

Supported field types: `bool`, integers, `float`, strings, enums, vectors, quaternions, colors, asset references, entity references, lists or structs of these, and optional values, which are `null` in JSON when missing. A field can also be any JSON object, for data whose form only the project knows, such as the properties of scripts.

| Consumer | Uses it for |
|---|---|
| Scene files | Save, load, version migration, prefab overrides |
| Inspector | Widgets, ranges, tooltips |
| Lua | `entity.PointLight.intensity = 5` |
| Agent tools | JSON Schemas, validation messages |
| Docs | Generated component reference |
| Tests | Round-trip every component; prove the showcase covers all of them |

Defaults are those of the C++ struct, so there is only one place to change them. Registration checks that each default can be saved and loaded.

All writes, whatever their source, pass through one function, `SetFields`. It checks types and ranges, and changes either everything it was given or nothing. Errors name the place, such as `RigidBody.mass: must be from 0.001 to 1000000.0`. `Scene` adds the check that referenced entities exist, and tells the owning system which component changed.

`FunctionRegistry`, added with the Lua bindings in M5, does the same for Lua functions: name, parameters, return type, documentation and implementation.

## 7. Errors, logging, crashes

- Engine code returns `Status` or `StatusOr<T>` (small types in `core`). Ignoring one is a compile error through `[[nodiscard]]`.
- Third-party code may throw. NVRHI's Vulkan backend uses C++ exceptions internally, so the compiler flag stays on, and any call that can throw is wrapped at the module boundary and converted to `Status`.
- `MO_CHECK` marks programmer errors and is active in release builds. Bad files, bad scripts and missing devices are **never** programmer errors; they return `Status`.
- Failures that must not stop a game:

| Failure | Behavior |
|---|---|
| Lua error | Log with stack trace, disable that script instance, continue |
| Missing asset | Visible placeholder (magenta material, silent sound), one log entry |
| No audio device | Continue silently, retry when devices change |
| Window minimized or resized | Skip rendering or rebuild the swapchain |
| GPU device lost | The editor saves a recovery copy of the scene. Show a message, exit cleanly |

- Logs are structured (time, level, category, message, fields), go to console and rotating files, and are readable by agent tools.
- On a crash, `CrashReporter` writes the reason, the stack addresses, the version and the last log entries to a local file: for games in `logs` beside the saved data, and for the editor in `.moengine/logs` of the project. Nothing is uploaded. To get names of functions from the report of an exported game, use `addr2line`, `atos` or the PDB with an unstripped build of that version. Builds with sanitizers leave this to them.

## 8. Threading

Version 1 is deliberately simple.

| Thread | Work |
|---|---|
| Main | Window, input, scripts, scene, render command recording |
| Job pool | Physics (through Jolt's job interface), asset loading, cooking |
| Audio | miniaudio callback; receives commands through a queue and never waits for the main thread |
| Agent transport (editor) | Reads messages and passes them to the main thread |

Only the main thread touches `Scene` and Lua. The renderer sees only the copied `RenderScene`, so it can move to its own thread later without changing game code.

## 9. Security

Projects, assets and packages may come from strangers.

- All file access goes through a virtual file system rooted at the project. Absolute paths, `..` and symlinks that leave the root are rejected.
- File parsers check sizes and offsets before allocating, and have fuzz tests (06 §2).
- Lua is sandboxed (04 §6). The agent interface has its own limits (05 §6).
