# 04 Gameplay

## 1. Components

| Component | Main fields |
|---|---|
| `Name` | `name`, `tags` |
| `Transform` | `position`, `rotation`, `scale` (local) |
| `Camera` | `fov`, `near`, `projection`, `ortho_size`, `exposure`, `tonemapper`, `priority` |
| `MeshRenderer` | `mesh`, `materials`, `overrides`, `visible`, `cast_shadows`, `receive_shadows` |
| `DirectionalLight` | `color`, `intensity`, `angular_size`, `cast_shadows`, `shadow_distance`, `shadow_bias` |
| `PointLight` | `color`, `intensity`, `range`, `cast_shadows`, `shadow_bias` |
| `SpotLight` | as `PointLight`, plus `inner_angle`, `outer_angle` |
| `Environment` | `hdri`, `rotation`, `intensity`, `sky_visible`, `occlusion`, `occlusion_radius`, `occlusion_strength`, `occlusion_full_resolution` |
| `RigidBody` | `type` (static, kinematic, dynamic), `mass`, damping, `gravity_scale`, axis locks, `continuous` |
| `BoxCollider`, `SphereCollider`, `CapsuleCollider`, `MeshCollider` | shape, `offset`, `friction`, `restitution`, `layer`, `is_trigger` |
| `CharacterController` | `height`, `radius`, `offset`, `max_slope`, `step_height`, `push_force`, `layer` |
| `AudioSource` | `clip`, `volume`, `pitch`, `loop`, `play_on_start`, `spatial`, distances, `bus` |
| `AudioListener` | none |
| `Script` | list of `{ script, properties }` |
| `UiText` | `text`, `font`, `size`, `color`, `anchor`, `offset`, `align`, `visible` |
| `UiImage` | `texture`, `color`, `size`, `anchor`, `offset`, `visible` |

The components for meshes and lights exist since M3, `Camera` and `Environment` since M4. `overrides`, `angular_size`, bias and the SSAO settings were added during M4.

The camera with the highest `priority` renders; among equals, the first in the hierarchy. `exposure` is in EV: each step of 1 doubles the brightness, and 0 leaves it as it is. An orthographic camera sees 10 km far, a perspective one has no limit. The first `Environment` in the hierarchy is used. A scene without one shows a clear message, not a black screen. Built-in meshes (cube, sphere, plane, cylinder, capsule) are always available, so a game can be made without importing models.

## 2. Physics

Jolt, stepped at the engine's fixed rate. `PhysicsWorld` simulates one scene. Before each step or query it compares its bodies with the components, if the scene has changed at all, and creates, moves or removes what differs. Systems therefore only edit components, and queries always see the current scene.

- A `RigidBody` plus one or more colliders on the entity or its children forms one body. Colliders without a `RigidBody` are static.
- Mesh colliders on dynamic bodies must be convex. Validation reports this in the editor; a running game logs it and uses the convex shape.
- Scale is baked into the shape. Shear and zero scale are rejected with an explanation. With uneven scale, spheres and capsules use the largest radius.
- Friction, restitution, layer and `is_trigger` belong to each collider, not to the body, so a body can have solid parts and triggers. Triggers do not add to its mass.
- **Who controls the transform:** physics for dynamic bodies, the game for the rest. Setting a dynamic body's transform from script is a teleport: it wakes the body and skips interpolation. Kinematic bodies are moved with velocity, so they push others properly.
- Dynamic bodies must be root entities, because a parent's transform and the simulation would conflict. This is validated; a running game logs it and keeps the body still.
- **Characters** move with the velocity that the game gives for each step, slide along walls, climb steps and slopes, and ride on what they stand on. Gravity is up to the game, which can then shape jumps as it likes. A character is a capsule at the root of the hierarchy. For everything else it is a kinematic body, so contacts, triggers and queries notice it.
- 16 named layers with a collision matrix in `project.json`.
- Contacts are collected during the step and delivered to Lua afterwards on the main thread, in the order in which the bodies were created. Entity IDs would not do, since those of spawned entities are random. A body that falls asleep still touches what it touched.
- The result does not depend on the number of threads.
- Bodies move at most 500 m/s, and must be within 1,000 km of the origin.
- Joints are left for after 1.0.

## 3. Audio

miniaudio's engine API, with a device of our own.

- `AudioMixer` plays sounds, and `AudioWorld` connects it to the `AudioSource` components of a scene.
- **Which sounds play is decided by the time of the game**, not by the sound card. A sound of one second ends after one second of game time. So `is_playing` is the same in each run, and without a sound card.
- Sounds up to 10 seconds are decoded in memory by a job, and until that is done while they play, as longer ones always are. The whole file stays in memory; there is no reading from disk while playing.
- Buses `master`, `music` and `sfx` each have a volume. The volume of `master` applies to all.
- Spatial sounds are panned, and their volume falls evenly from `min_distance` to `max_distance`, where they are silent. The player hears from the `AudioListener`, or from the camera that is drawn if there is none.
- At most 64 simultaneous voices; the quietest is stopped first, which can be the new one. A paused one counts as silent.
- Volume changes, stops and pauses take 10 ms, to avoid clicks.
- The decoders are compiled so that numbers wrap around. In damaged files they exceed their range, which C leaves undefined.
- miniaudio does not protect all values against changes while it mixes. Changes therefore go through a queue, and only the thread that mixes applies them. It never waits for the game.
- Without a device, or when it is lost, the game goes on silently and tries again every 5 seconds.
- Tests use the mixer without a device and check the rendered samples.

## 4. Input

- Raw state for keyboard, mouse and gamepads, from GLFW. Keys mean places on the keyboard, named as on a US layout. All connected gamepads act as one; telling players apart is left for after 1.0.
- **Actions** in `project.json` map names to inputs, for example `rotate` to `Up`, `W` and gamepad `A`. Scripts should use actions, and agents can press them directly.
- **Axes** give a number from -1 to 1 from two sets of buttons and gamepad sticks or triggers. Sticks have a round dead zone.
- Each press is seen by exactly one fixed step and one frame, however many of the other there are in between, and even if it is released at once.
- Losing window focus releases all buttons, but not what an agent holds.
- Tests and agents inject events at the same entry point as GLFW, so injected and real input follow the same path.

## 5. Game UI

A small overlay for scores, messages and menus:

- `UiText` and `UiImage`, placed relative to one of nine screen anchors, scaled from a 1080-pixel reference height. The anchor is also the point of the element that is placed there, so an element at `bottom_right` with offset 0 touches both edges.
- Elements are drawn in the order of the hierarchy, later ones in front. An entity's image is behind its text. The transforms of entities do not matter.
- UTF-8 text with a bundled default font, Roboto, which also fills in for letters that another font lacks. It has Latin, Greek and Cyrillic letters. Right-to-left and complex scripts are not supported in version 1, and lines break only at `\n`.
- Letters are drawn once for each size and kept in one image of 2048 by 2048 pixels. When it is full, it starts again with what is on the screen. If that is too much, some letters are missing and a warning is logged.
- FreeType draws TrueType and OpenType fonts (`.ttf`, `.otf`), without hinting. A variable font has its default shape. A font is refused unless its list of tables and all checksums are right, because damage would otherwise show only as wrong shapes. Fuzz tests draw with fonts that are wrong but have right checksums.
- Clickable areas through `Ui.is_hovered(entity)` and `Ui.is_clicked(entity)`. An element counts even if another one is in front of it.
- Without a window, the screen is 1920 by 1080.

## 6. Lua runtime

```lua
-- assets/scripts/spinner.lua
local Spinner = {
  properties = {
    speed = { type = "float", default = 90, min = 0, max = 720 },
  },
}

function Spinner:on_start()
  self.time = 0
end

function Spinner:on_update(dt)
  self.entity.Transform:rotate(Vec3.up, self.speed * dt)
  if Input.is_pressed("explode") then
    Scene.spawn("prefabs/explosion", { position = self.entity.Transform.world_position })
    self.entity:destroy()
  end
end

return Spinner
```

A script file returns a table, which acts as a class. Each `Script` component entry creates its own instance with `self.entity` and the declared properties. Properties appear in the inspector and in agent schemas.

| Callback | When |
|---|---|
| `on_start()` | Before the first update, once |
| `on_update(dt)` | Every frame |
| `on_fixed_update(dt)` | Every physics step, before physics |
| `on_collision_enter(contact)`, `on_collision_exit(other)` | After the step |
| `on_trigger_enter(other)`, `on_trigger_exit(other)` | After the step |
| `on_destroy()` | When destroyed or the scene unloads |

**Order:** by scene hierarchy, then position in the component's list. It is stable between runs. Scripts of entities that are created meanwhile start in the next step or frame.

**Contacts:** `contact` has `other`, `point`, `normal` (away from the other) and `speed`. Scripts on the body and on the child with the collider are called. A body with several colliders touches another one only once: `enter` comes with the first pair of colliders, and `exit` with the last.

**Properties** have a `type`, and optionally `default`, `doc`, and for numbers `min` and `max`. Types are `bool`, `int`, `float`, `string`, `vec2`, `vec3`, `vec4`, `color`, `entity` and `asset`. A wrong value in a scene is logged, and the default used. Changes to the component have no effect on a script that runs already.

**Errors** stop only the script instance, with a message that names the entity, the file and the line. `on_destroy` is not called after an error.

**Sandbox**

- Available: `math`, `string`, `table`, `utf8`, `coroutine` and safe basic functions. `print` writes to the log.
- Everything is the same in each run: `math.random` is seeded by the engine, and `pairs` visits names in the same order. Only the order of keys that are tables or functions can differ.
- Removed: `io`, `os`, `debug`, `package`, `dofile`, `loadfile`, `string.dump`, and loading of bytecode.
- `require("scripts.board")` loads only from the project's assets.
- Limits for each call from the engine: 256 MB of memory, 50 million instructions, and 10 seconds for scripts that spend their time in slow library functions. They are configurable, and `pcall` cannot get around them. The error names the line.
- Global variables are errors, because a misspelled name would otherwise be a new variable. Scripts share data through modules.
- Finalizers (`__gc`) are refused, since they would run at any time. `table` functions refuse tables with `__len`, which could make them run forever.
- Lua checks limits only between instructions of a script, and a search for a pattern can take years. So we compile a copy of `lstrlib.c` that also checks them during a search.

**Binding rules**

- Lua reports errors by jumping out of C code, which skips C++ destructors. Bound functions therefore never call a raising Lua function directly. They read arguments with non-raising checks and return `StatusOr`; a single wrapper raises the Lua error after all C++ objects are gone. Only a few files of the `script` module may include Lua's headers, which `tools/check_layers.py` enforces.
- Vectors, rotations and colors are values whose fields cannot be changed. `entity.Transform.position.x = 5` would otherwise change a copy without effect; now it says what to do instead.
- Entities in Lua are checked handles. Using a destroyed one raises "entity was destroyed", never a crash. `entity:is_valid()` tests it.
- Component access goes by entity and field on each use; Lua never holds a pointer to component memory. Writes go through `SetFields`, with its checks for type and range. A release build needs about 0.14 µs to read a field and 0.35 µs to write one.
- Lists and tables are copied between Lua and C++, so changing `entity.Name.tags[1]` needs an assignment of the whole list. Tables with a metatable, such as script instances, are passed by reference.
- Entities that scripts create get the same IDs in each run.
- Reloading a script keeps each instance's `self` data and swaps its functions. New properties get their value, and scripts that had stopped because of an error continue. If the new file has an error, the old one stays. After a change to a module, all modules are loaded again and lose their data.

## 7. Lua API

The reference in `docs/reference/lua.md` and type stubs for editor autocompletion are generated from `FunctionRegistry`. This table is the contract for 1.0.

| Module | Functions |
|---|---|
| `Scene` | `create(name, parent?)`, `spawn(prefab, options?)`, `find(name)`, `find_all_with_tag(tag)`, `find_all_with(component)`, `load(scene)`, `reload()`, `current()` |
| Entity | `destroy()`, `is_valid()`, `id()`, `name`, `add(component, values?)`, `remove(component)`, `has(component)`, `get(component)`, `parent()`, `set_parent(entity, keep_world?)`, `children()`, `has_tag(tag)`, `add_tag(tag)`, `remove_tag(tag)`, `script(name)` |
| Component | read and write any registered field: `entity.PointLight.intensity = 5`; `entity()` |
| `Transform` | `world_position`, `world_rotation`, `forward()`, `right()`, `up()`, `translate(v)`, `rotate(axis, degrees)`, `look_at(target, up?)`, `euler` |
| `RigidBody` | `velocity`, `angular_velocity`, `add_force(v, point?)`, `add_impulse(v, point?)`, `add_torque(v)`, `move_kinematic(position, rotation?)`, `sleep()`, `wake()` |
| `CharacterController` | `move(velocity)`, `velocity()`, `is_grounded()`, `ground_normal()` |
| `Physics` | `raycast(origin, direction, distance, options?)`, `raycast_all(…)`, `sphere_cast(…)`, `overlap_box(…)`, `overlap_sphere(…)`, `gravity`, `set_layer_collision(a, b, enabled)` |
| `Input` | `is_down(action)`, `is_pressed(action)`, `is_released(action)`, `axis(name)`, `is_key_down(key)`, `mouse_position()`, `mouse_delta()`, `scroll()`, `set_cursor_locked(locked)` |
| `Audio` | `play(clip, options?)`, `set_bus_volume(bus, volume)`, `stop_all()` |
| `AudioSource` | `play()`, `stop()`, `pause()`, `is_playing()` |
| `Camera` component | `screen_to_ray(point)`, `world_to_screen(point)` |
| `Ui` | `is_hovered(entity)`, `is_clicked(entity)`, `screen_size()` |
| `Time` | `now()`, `delta()`, `fixed_delta()`, `scale`, `frame()` |
| `Timer` | `after(seconds, fn)`, `every(seconds, fn)`, `cancel(id)`; cancelled when the owning entity is destroyed |
| `Random` | `seed(n)`, `range(a, b)`, `int(a, b)`, `pick(list)` |
| `Save` | `set(key, value)`, `get(key, default?)`, `delete(key)`; JSON values, 1 MB per game |
| `Log` | `info(…)`, `warn(…)`, `error(…)` |
| `Assets` | `exists(path)`, `preload(paths, on_done)` |
| `App` | `quit()`, `version()`, `platform()`, `set_window_title(text)`, `set_fullscreen(on)` |
| Math types | `Vec2`, `Vec3`, `Vec4`, `Quat`, `Color`, with operators and the usual functions |

Options of the physics functions: `layers`, a list of names, `triggers` and `ignore`. A hit has `entity`, `collider`, `point`, `normal` and `distance`. Options of `Audio.play`: `volume`, `pitch`, `loop`, `bus`, `position`, `min_distance` and `max_distance`. Unknown options are errors.

`Scene.spawn` options: `position`, `rotation`, `scale`, `parent`, `name`, and `properties` for script values.
