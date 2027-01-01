# Lua reference

A `?` marks what can be left out or be nil. Functions with a colon are called on
a value: `Entity:destroy()` means `self.entity:destroy()`. Properties are read
and written like fields.

## Callbacks

Functions of a script that the engine calls.

- `on_start()`  
  Once, before anything else.
- `on_update(delta)`  
  Each frame, with the seconds since the last one.
- `on_fixed_update(delta)`  
  60 times per second of game time, before physics moves.
- `on_collision_enter(contact)`  
  Colliders of this entity and another one begin to touch. `contact` has the entity `other`, `point`, `normal` and `speed`.
- `on_collision_exit(other)`  
  They no longer touch. `other` is the entity.
- `on_trigger_enter(other)`  
  Instead of on_collision_enter if one is a trigger.
- `on_trigger_exit(other)`  
  Instead of on_collision_exit if one is a trigger.
- `on_destroy()`  
  The entity, the script or the scene ends.

## Functions

### App

- `App.platform() -> string`  
  "windows", "linux" or "macos".
- `App.quit()`  
  Ends the game after this frame.
- `App.set_fullscreen(fullscreen: boolean)`  
  Whether the game fills the whole screen.
- `App.set_window_title(title: string)`  
  Changes the title of the window.
- `App.version() -> string`  
  The version of the game, from its project.

### Assets

- `Assets.exists(path: string) -> boolean`  
  Whether there is an asset, such as "prefabs/explosion".
- `Assets.preload(paths: list of string, on_done?: function)`  
  Loads assets, and those that they use, so that the game need not wait when it uses them. Then calls `on_done`, unless the script has ended. They stay in memory during this scene and the next one.

### Audio

- `Audio.play(clip: string, options?: table)`  
  Plays a sound once, such as "audio/jump". Options are `volume`, `pitch`, `loop`, `bus`, which is "sfx" or "music", `position` for a sound in the world, and its `min_distance` and `max_distance`.
- `Audio.set_bus_volume(bus: string, volume: number)`  
  The volume of all sounds of "music" or "sfx", or of everything with "master", from 0 to 10.
- `Audio.stop_all()`  
  Stops all sounds.

### AudioSource

- `AudioSource:is_playing() -> boolean`  
  Not while it is paused.
- `AudioSource:pause()`  
  Stops until the next play().
- `AudioSource:play()`  
  Continues after a pause, and otherwise starts from the beginning.
- `AudioSource:stop()`  
  Stops the sound.

### Camera

- `Camera:screen_to_ray(point: Vec2) -> table`  
  The line behind a point of the screen in pixels, such as Input.mouse_position(). It has an `origin` and a `direction`, for Physics.raycast.
- `Camera:world_to_screen(point: Vec3) -> Vec2?`  
  Where a point of the world is on the screen in pixels, which can be outside of it. Nil if it is behind the camera.

### CharacterController

- `CharacterController:ground_normal() -> Vec3?`  
  Points away from the ground. Nil in the air.
- `CharacterController:is_grounded() -> boolean`  
  Whether it stands on something that is not too steep.
- `CharacterController:move(velocity: Vec3)`  
  Moves the character during the next step, as far as nothing is in the way. Call it in each on_fixed_update. Add gravity to the velocity while the character is not on the ground.
- `CharacterController:velocity() -> Vec3`  
  How the character really moved in the last step.

### Color

- `Color.black`  
  (0, 0, 0)
- `Color.blue`  
  (0, 0, 1)
- `Color.clear`  
  Invisible.
- `Color.green`  
  (0, 1, 0)
- `Color.red`  
  (1, 0, 0)
- `Color.white`  
  (1, 1, 1)
- `Color.from_hex(text: string) -> Color`  
  The color that is written like this in design programs, such as "#ff8000" or, with opacity, "#ff800080".
- `Color.new(r: number, g: number, b: number, a?: number) -> Color`  
  A color from linear channels, which can be above 1 for bright light. Written as `Color(r, g, b, a)`. `a` is 1 if left out, which is opaque.
- `Color:lerp(other: Color, t: number) -> Color`  
  A mixture: 0 is this color and 1 is the other.
- `Color:to_hex() -> string`  
  The text for Color.from_hex, with opacity.

### Component

- `Component:entity() -> Entity`  
  The entity that has this component.

### Entity

- `Entity.name: string`  
  The name, which other entities may have too.
- `Entity:add(component: string, values?: table) -> Component`  
  Adds a component, such as "PointLight", with values for some of its fields.
- `Entity:add_tag(tag: string)`  
  Adds a tag, unless the entity has it already.
- `Entity:children() -> list of Entity`  
  A list of the entities directly below.
- `Entity:destroy()`  
  Destroys the entity and everything below it, after all scripts had their turn. Until then it is still valid.
- `Entity:get(component: string) -> Component?`  
  A component, or nil if the entity has none. `entity.PointLight` does the same, but fails if there is none.
- `Entity:has(component: string) -> boolean`  
  Whether the entity has a component.
- `Entity:has_tag(tag: string) -> boolean`  
  Whether the entity has a tag.
- `Entity:id() -> string`  
  The ID, as in the scene's file.
- `Entity:is_valid() -> boolean`  
  Whether the entity still exists. Everything else fails if not.
- `Entity:parent() -> Entity?`  
  The parent, or nil at the top.
- `Entity:remove(component: string)`  
  Removes a component. Name and Transform cannot be removed.
- `Entity:remove_tag(tag: string)`  
  Removes a tag, if the entity has it.
- `Entity:script(name: string) -> object?`  
  The `self` of another script, such as "player" for scripts/player.lua, or nil if the entity has none.
- `Entity:set_parent(parent?: Entity, keep_world?: boolean)`  
  Moves the entity below another one, or to the top if it is nil. With `keep_world`, it stays where it is in the world. Otherwise its Transform stays the same.

### Input

- `Input.axis(name: string) -> number`  
  The value of an axis, from -1 to 1.
- `Input.is_down(action: string) -> boolean`  
  Whether an action of the project is held.
- `Input.is_key_down(key: string) -> boolean`  
  Whether a key or button is held, such as "Space", "MouseLeft" or "GamepadA". Actions are better, since players can change them.
- `Input.is_pressed(action: string) -> boolean`  
  Whether an action was pressed since the last frame or, in on_fixed_update, the last step.
- `Input.is_released(action: string) -> boolean`  
  Whether an action was released. Otherwise like Input.is_pressed.
- `Input.mouse_delta() -> Vec2`  
  How far the mouse moved since the last frame or step, in pixels.
- `Input.mouse_position() -> Vec2`  
  In pixels from the top left corner, with +Y down.
- `Input.scroll() -> Vec2`  
  How far the wheel turned since the last frame.
- `Input.set_cursor_locked(locked: boolean)`  
  Hides the mouse pointer and lets the mouse move without limit, for looking around.

### Log

- `Log.error(message: string)`  
  Writes an error to the log. The script goes on.
- `Log.info(message: string)`  
  Writes to the log.
- `Log.warn(message: string)`  
  Writes a warning to the log.

### Physics

- `Physics.gravity: Vec3`  
  Meters per second squared. A new scene starts with that of the project.
- `Physics.overlap_box(center: Vec3, size: Vec3, rotation?: Quat, options?: table) -> list of Entity`  
  A list of the entities whose colliders touch a box. Options are as for Physics.raycast.
- `Physics.overlap_sphere(center: Vec3, radius: number, options?: table) -> list of Entity`  
  A list of the entities whose colliders touch a sphere. Options are as for Physics.raycast.
- `Physics.raycast(origin: Vec3, direction: Vec3, distance: number, options?: table) -> table?`  
  The closest collider that a ray hits, or nil. The result has `entity`, which is the body or, without one, the collider, `collider`, `point`, `normal` and `distance`. Options are `layers`, a list of names, `triggers`, which is true to find them too, and `ignore`, an entity.
- `Physics.raycast_all(origin: Vec3, direction: Vec3, distance: number, options?: table) -> list of table`  
  A list of all colliders that a ray hits, from near to far. Otherwise like Physics.raycast.
- `Physics.set_layer_collision(a: string, b: string, enabled: boolean)`  
  Whether colliders in two layers can touch each other. A new scene starts with the settings of the project.
- `Physics.sphere_cast(origin: Vec3, radius: number, direction: Vec3, distance: number, options?: table) -> table?`  
  The first collider that a moving sphere hits, or nil. The radius and the distance are at most 10000. Otherwise like Physics.raycast.

### Quat

- `Quat.identity`  
  No rotation.
- `Quat.from_axis_angle(axis: Vec3, degrees: number) -> Quat`  
  A rotation around an axis.
- `Quat.from_euler(x: number, y: number, z: number) -> Quat`  
  A rotation from angles in degrees: x is pitch, y is yaw and z is roll. Roll happens first, then pitch, then yaw.
- `Quat.look_rotation(forward: Vec3, up?: Vec3) -> Quat`  
  The rotation of something that looks in a direction. `up` says where its top points, as far as possible, and is Vec3.up if left out.
- `Quat.new(x: number, y: number, z: number, w: number) -> Quat`  
  A rotation from the four numbers of a quaternion. Usually one of the other functions is easier.
- `Quat:angle(other: Quat) -> number`  
  How far one rotation is from another, in degrees from 0 to 180.
- `Quat:dot(other: Quat) -> number`  
  The sum of the products of the fields.
- `Quat:euler() -> Vec3`  
  The angles in degrees that Quat.from_euler takes.
- `Quat:inverse() -> Quat`  
  The rotation back.
- `Quat:normalized() -> Quat`  
  The same rotation with length 1.
- `Quat:slerp(other: Quat, t: number) -> Quat`  
  A rotation on the shortest way to the other one: 0 is this one and 1 is the other.

### Random

- `Random.int(a: integer, b: integer) -> integer`  
  A whole number from `a` to `b`.
- `Random.pick(list: list of any) -> any?`  
  One of the values in a list.
- `Random.range(a: number, b: number) -> number`  
  A number from `a` up to `b`.
- `Random.seed(seed: integer)`  
  Starts the sequence that belongs to a number. Exported games begin with another one each time. In the editor and in tests, it is always the same, so that everything can be repeated.

### RigidBody

- `RigidBody.angular_velocity: Vec3`  
  Radians per second, around the axis along which it points.
- `RigidBody.velocity: Vec3`  
  Meters per second.
- `RigidBody:add_force(force: Vec3, point?: Vec3)`  
  Pushes the body during the next step, in newtons. Call it in each on_fixed_update to go on pushing. `point` is in the world, and the center of mass if it is left out.
- `RigidBody:add_impulse(impulse: Vec3, point?: Vec3)`  
  Changes the velocity at once, in newton seconds. `point` is as for add_force.
- `RigidBody:add_torque(torque: Vec3)`  
  Turns the body during the next step, in newton meters.
- `RigidBody:move_kinematic(position: Vec3, rotation?: Quat)`  
  Moves a kinematic body to a place in the world during the next step, so that it pushes what is in the way.
- `RigidBody:sleep()`  
  Stops simulating the body until something touches it.
- `RigidBody:wake()`  
  Ends sleep.

### Save

- `Save.delete(key: string)`  
  Deletes a value, if there is one.
- `Save.get(key: string, default?: any) -> any?`  
  What was saved, or `default` if there is nothing.
- `Save.set(key: string, value?: any)`  
  Remembers a value after the game ends: a number, text, boolean, or a list or table of them. Nil deletes it.

### Scene

- `Scene.create(name: string, parent?: Entity) -> Entity`  
  Creates an entity, below `parent` or at the top.
- `Scene.current() -> string?`  
  The path of the current scene, or nil if it does not come from a file.
- `Scene.find(name: string) -> Entity?`  
  The first entity in the hierarchy with this name, or nil.
- `Scene.find_all_with(component: string) -> list of Entity`  
  A list of all entities with a component, such as "PointLight", in the order of the hierarchy.
- `Scene.find_all_with_tag(tag: string) -> list of Entity`  
  A list of all entities with this tag, in the order of the hierarchy.
- `Scene.load(scene: string)`  
  Replaces the scene after this frame by another one, such as "scenes/level2". Fails if it cannot be loaded.
- `Scene.reload()`  
  Starts the current scene again after this frame.
- `Scene.spawn(prefab: string, options?: table) -> Entity`  
  Creates a copy of a prefab, such as "prefabs/explosion", and returns its root. Options are `position`, `rotation` and `scale`, relative to the parent, `parent`, `name`, and `properties` with values for those that its scripts declare.

### Time

- `Time.scale: number`  
  How fast the game goes, from 0 to 10. With 0, only on_update is called, with a time of 0.
- `Time.delta() -> number`  
  Seconds since the last frame or fixed step.
- `Time.fixed_delta() -> number`  
  Seconds between two fixed steps.
- `Time.frame() -> integer`  
  How many frames there were before this one.
- `Time.now() -> number`  
  Seconds of game time since the game started.

### Timer

- `Timer.after(seconds: number, callback: function) -> integer`  
  Calls a function once, after some time. Returns a number for Timer.cancel. The timer ends with the script that made it.
- `Timer.cancel(id: integer)`  
  Ends a timer, unless it has ended already.
- `Timer.every(seconds: number, callback: function) -> integer`  
  Calls a function again and again, at most once per frame. Otherwise like Timer.after.

### Transform

- `Transform.euler: Vec3`  
  `rotation` as angles in degrees, see Quat.from_euler.
- `Transform.world_position: Vec3`  
  Where the entity is in the world.
- `Transform.world_rotation: Quat`  
  The rotation in the world, which includes those of all parents.
- `Transform:forward() -> Vec3`  
  Where the entity looks, as a direction in the world.
- `Transform:look_at(target?: any, up?: Vec3)`  
  Turns the entity to look at a position in the world or at another entity. `up` says where its top points, as far as possible, and is Vec3.up if left out.
- `Transform:right() -> Vec3`  
  To the right of the entity, as a direction in the world.
- `Transform:rotate(axis: Vec3, degrees: number)`  
  Turns the entity around one of its own directions. Vec3.up turns it to its left.
- `Transform:translate(offset: Vec3)`  
  Adds an offset to `position`, which is relative to the parent.
- `Transform:up() -> Vec3`  
  Above the entity, as a direction in the world.

### Ui

- `Ui.is_clicked(entity: Entity) -> boolean`  
  Whether the left mouse button was pressed over the UiText or UiImage of an entity since the last frame or step.
- `Ui.is_hovered(entity: Entity) -> boolean`  
  Whether the mouse is over the UiText or UiImage of an entity.
- `Ui.screen_size() -> Vec2`  
  The size of the picture in pixels.

### Vec2

- `Vec2.one`  
  All fields are 1.
- `Vec2.zero`  
  All fields are 0.
- `Vec2.new(x: number, y: number) -> Vec2`  
  A vector. Written as `Vec2(x, y)`.
- `Vec2:distance(other: Vec2) -> number`  
  How far apart two points are.
- `Vec2:dot(other: Vec2) -> number`  
  The sum of the products of the fields.
- `Vec2:length() -> number`  
  The length.
- `Vec2:length_squared() -> number`  
  The square of the length, which is faster to compute.
- `Vec2:lerp(other: Vec2, t: number) -> Vec2`  
  A point on the way to the other one: 0 is here and 1 is there.
- `Vec2:normalized() -> Vec2`  
  The same direction with length 1. Zero stays zero.

### Vec3

- `Vec3.back`  
  (0, 0, 1)
- `Vec3.down`  
  (0, -1, 0)
- `Vec3.forward`  
  (0, 0, -1)
- `Vec3.left`  
  (-1, 0, 0)
- `Vec3.one`  
  All fields are 1.
- `Vec3.right`  
  (1, 0, 0)
- `Vec3.up`  
  (0, 1, 0)
- `Vec3.zero`  
  All fields are 0.
- `Vec3.new(x: number, y: number, z: number) -> Vec3`  
  A vector. Written as `Vec3(x, y, z)`. Y is up.
- `Vec3:angle(other: Vec3) -> number`  
  The angle between two directions, in degrees from 0 to 180.
- `Vec3:cross(other: Vec3) -> Vec3`  
  A vector at a right angle to both.
- `Vec3:distance(other: Vec3) -> number`  
  How far apart two points are.
- `Vec3:dot(other: Vec3) -> number`  
  The sum of the products of the fields.
- `Vec3:length() -> number`  
  The length.
- `Vec3:length_squared() -> number`  
  The square of the length, which is faster to compute.
- `Vec3:lerp(other: Vec3, t: number) -> Vec3`  
  A point on the way to the other one: 0 is here and 1 is there.
- `Vec3:normalized() -> Vec3`  
  The same direction with length 1. Zero stays zero.
- `Vec3:reflect(normal: Vec3) -> Vec3`  
  The direction after bouncing off a surface with this normal.

### Vec4

- `Vec4.one`  
  All fields are 1.
- `Vec4.zero`  
  All fields are 0.
- `Vec4.new(x: number, y: number, z: number, w: number) -> Vec4`  
  A vector. Written as `Vec4(x, y, z, w)`.
- `Vec4:distance(other: Vec4) -> number`  
  How far apart two points are.
- `Vec4:dot(other: Vec4) -> number`  
  The sum of the products of the fields.
- `Vec4:length() -> number`  
  The length.
- `Vec4:length_squared() -> number`  
  The square of the length, which is faster to compute.
- `Vec4:lerp(other: Vec4, t: number) -> Vec4`  
  A point on the way to the other one: 0 is here and 1 is there.
- `Vec4:normalized() -> Vec4`  
  The same direction with length 1. Zero stays zero.

## Components

Read and write their fields with `entity.PointLight.intensity`.

### AudioListener component

Where the player hears from. Otherwise, that is the camera.

### AudioSource component

Plays a sound.

- `clip`: asset path?. Default: `null`.
- `volume`: number, from 0 to 10. Default: `1`.
- `pitch`: number, from 0.1 to 10. Default: `1`. 2 is twice as fast and an octave higher.
- `loop`: boolean. Default: `false`.
- `play_on_start`: boolean. Default: `true`.
- `spatial`: boolean. Default: `true`. Whether it is heard from where the entity is.
- `min_distance`: number, from 0 to 10000, in m. Default: `1`. Closer than this, it is not louder.
- `max_distance`: number, from 0 to 10000, in m. Default: `50`. From here on, it is silent.
- `bus`: "master" or "music" or "sfx". Default: `"sfx"`.

### BoxCollider component

Lets things touch a box.

- `size`: Vec3, from 0.001 to 10000, in m. Default: `[1,1,1]`.
- `offset`: Vec3, in m. Default: `[0,0,0]`.
- `friction`: number, from 0 to 100. Default: `0.5`. Two surfaces use the square root of the product.
- `restitution`: number, from 0 to 1. Default: `0`. How much bounces back. The larger one of two surfaces counts.
- `layer`: string. Default: `"default"`. Decides what it collides with. Layers are set up in the project.
- `is_trigger`: boolean. Default: `false`. Reports what touches it, but stops nothing.

### Camera component

Shows the scene, looking along the -Z axis.

- `projection`: "perspective" or "orthographic". Default: `"perspective"`.
- `fov`: number, from 0.01 to 3.1, in rad. Default: `1.0472`. Vertical angle of a perspective camera.
- `ortho_size`: number, from 0.001 to 1e+06, in m. Default: `5`. Half the visible height of an orthographic camera.
- `near`: number, from 0.001 to 1000, in m. Default: `0.1`. Nothing closer is visible.
- `exposure`: number, from -32 to 32, in EV. Default: `0`. Each step of 1 doubles the brightness.
- `tonemapper`: "neutral" or "aces" or "none". Default: `"neutral"`.
- `priority`: integer. Default: `0`. The camera with the highest priority is used.

### CapsuleCollider component

Lets things touch a cylinder with round ends, along the Y axis.

- `radius`: number, from 0.001 to 10000, in m. Default: `0.5`.
- `height`: number, from 0.001 to 10000, in m. Default: `2`. Including both round ends.
- `offset`: Vec3, in m. Default: `[0,0,0]`.
- `friction`: number, from 0 to 100. Default: `0.5`. Two surfaces use the square root of the product.
- `restitution`: number, from 0 to 1. Default: `0`. How much bounces back. The larger one of two surfaces counts.
- `layer`: string. Default: `"default"`. Decides what it collides with. Layers are set up in the project.
- `is_trigger`: boolean. Default: `false`. Reports what touches it, but stops nothing.

### CharacterController component

Lets the game move the entity like a person, who slides along walls and climbs steps. Must be a root entity.

- `height`: number, from 0.001 to 10000, in m. Default: `1.8`. Including both round ends.
- `radius`: number, from 0.001 to 10000, in m. Default: `0.3`.
- `offset`: Vec3, in m. Default: `[0,0,0]`. Of the middle. The position of the entity is there if it is 0.
- `max_slope`: number, from 0 to 1.5707, in rad. Default: `0.8727`. It cannot climb steeper ground.
- `step_height`: number, from 0 to 100, in m. Default: `0.3`. How high the steps are that it can climb.
- `push_force`: number, from 0 to 1e+06, in N. Default: `500`. How hard it can push dynamic bodies.
- `layer`: string. Default: `"default"`. Decides what it collides with. Layers are set up in the project.

### DirectionalLight component

Light from far away along the -Z axis, such as the sun.

- `color`: Vec3, from 0 to 1. Default: `[1,1,1]`.
- `intensity`: number, from 0 to 1e+09, in lx. Default: `3`.
- `angular_size`: number, from 0 to 1, in rad. Default: `0.0093`. How large the light looks. Larger lights have softer shadows.
- `cast_shadows`: boolean. Default: `true`. Only the first light in the hierarchy with this set has shadows.
- `shadow_distance`: number, from 1 to 10000, in m. Default: `100`. How far from the camera there are shadows. Less is sharper.
- `shadow_bias`: number, from 0 to 10. Default: `2`. Raise it if surfaces show dark speckles.

### Environment component

Light from all around, and the sky.

- `hdri`: asset path?. Default: `null`. Without one, a neutral gradient is used.
- `rotation`: number, in rad. Default: `0`. Around the +Y axis.
- `intensity`: number, from 0 to 1e+06. Default: `1`.
- `sky_visible`: boolean. Default: `true`.
- `occlusion`: boolean. Default: `true`. Darkens this light in corners and where objects touch.
- `occlusion_radius`: number, from 0 to 100, in m. Default: `0.5`. How far away things can block light.
- `occlusion_strength`: number, from 0 to 1. Default: `1`.
- `occlusion_full_resolution`: boolean. Default: `false`. Four times the work, for finer detail.

### MeshCollider component

Lets things touch a mesh.

- `mesh`: asset path?. Default: `null`.
- `convex`: boolean. Default: `false`. Uses the smallest convex shape around the mesh. Faster, and required for dynamic bodies.
- `offset`: Vec3, in m. Default: `[0,0,0]`.
- `friction`: number, from 0 to 100. Default: `0.5`. Two surfaces use the square root of the product.
- `restitution`: number, from 0 to 1. Default: `0`. How much bounces back. The larger one of two surfaces counts.
- `layer`: string. Default: `"default"`. Decides what it collides with. Layers are set up in the project.
- `is_trigger`: boolean. Default: `false`. Reports what touches it, but stops nothing.

### MeshRenderer component

Draws a mesh.

- `mesh`: asset path?. Default: `null`.
- `materials`: list of asset path?. Default: `[]`. One for each material slot of the mesh.
- `overrides`: list of MaterialOverride. Default: `[]`. Changes to these materials for this object, in the same order.
- `visible`: boolean. Default: `true`.
- `cast_shadows`: boolean. Default: `true`.
- `receive_shadows`: boolean. Default: `true`.

### Name component

What the entity is called. Every entity has this.

- `name`: string. Default: `""`. Need not be unique.
- `tags`: list of string. Default: `[]`. For finding groups of entities.

### PointLight component

Shines in all directions.

- `color`: Vec3, from 0 to 1. Default: `[1,1,1]`.
- `intensity`: number, from 0 to 1e+09, in cd. Default: `10`.
- `range`: number, from 0.001 to 1e+06, in m. Default: `10`.
- `cast_shadows`: boolean. Default: `false`.
- `shadow_bias`: number, from 0 to 10. Default: `2`. Raise it if surfaces show dark speckles.

### RigidBody component

Moves the entity as one rigid body, with all colliders on it and below it.

- `type`: "static" or "kinematic" or "dynamic". Default: `"dynamic"`. Physics moves dynamic bodies, which must be root entities. The game moves kinematic ones, which push others.
- `mass`: number, from 0.001 to 1e+06, in kg. Default: `1`.
- `linear_damping`: number, from 0 to 100. Default: `0.05`. How much velocity is lost per second.
- `angular_damping`: number, from 0 to 100. Default: `0.05`. How much rotation is lost per second.
- `gravity_scale`: number, from -100 to 100. Default: `1`.
- `lock_position`: AxisLocks. Keeps it from moving along these axes of the world.
- `lock_rotation`: AxisLocks. Keeps it from turning around these axes of the world.
- `continuous`: boolean. Default: `false`. Keeps small, fast bodies from passing through thin walls. Slower.

### Script component

Gives behavior to an entity.

- `scripts`: list of ScriptEntry. Default: `[]`. Run in this order. Changes to `properties` have no effect on scripts that already run.

### SphereCollider component

Lets things touch a sphere.

- `radius`: number, from 0.001 to 10000, in m. Default: `0.5`.
- `offset`: Vec3, in m. Default: `[0,0,0]`.
- `friction`: number, from 0 to 100. Default: `0.5`. Two surfaces use the square root of the product.
- `restitution`: number, from 0 to 1. Default: `0`. How much bounces back. The larger one of two surfaces counts.
- `layer`: string. Default: `"default"`. Decides what it collides with. Layers are set up in the project.
- `is_trigger`: boolean. Default: `false`. Reports what touches it, but stops nothing.

### SpotLight component

Shines a cone along the -Z axis.

- `color`: Vec3, from 0 to 1. Default: `[1,1,1]`.
- `intensity`: number, from 0 to 1e+09, in cd. Default: `10`.
- `range`: number, from 0.001 to 1e+06, in m. Default: `10`.
- `inner_angle`: number, from 0 to 1.5707963267948966, in rad. Default: `0.35`. From the middle to where the light starts to fade.
- `outer_angle`: number, from 0 to 1.5707963267948966, in rad. Default: `0.5`. From the middle to where the light ends.
- `cast_shadows`: boolean. Default: `false`.
- `shadow_bias`: number, from 0 to 10. Default: `2`. Raise it if surfaces show dark speckles.

### Transform component

Where the entity is, relative to its parent. Every entity has this.

- `position`: Vec3, in m. Default: `[0,0,0]`.
- `rotation`: Quat. Default: `[0,0,0,1]`.
- `scale`: Vec3. Default: `[1,1,1]`.

### UiImage component

An image in front of the scene, in the same order as UiText.

- `texture`: asset path?. Default: `null`. Without one, the area has just the color.
- `color`: Color. Default: `[1,1,1,1]`.
- `size`: Vec2, from 0 to 1e+05, in pixels. Default: `[100,100]`. On a screen with 1080 rows, as all lengths here.
- `anchor`: "top_left" or "top" or "top_right" or "left" or "center" or "right" or "bottom_left" or "bottom" or "bottom_right". Default: `"top_left"`. Where on the screen it is.
- `offset`: Vec2, in pixels. Default: `[0,0]`. From the anchor, right and down, on a screen with 1080 rows.
- `visible`: boolean. Default: `true`.

### UiText component

Text in front of the scene. Elements that come later in the tree of the scene are in front of others.

- `text`: string. Default: `""`.
- `font`: asset path?. Default: `null`. Without one, or for letters that it lacks, a default font.
- `size`: number, from 1 to 1000, in pixels. Default: `48`. Height of a line, on a screen with 1080 rows.
- `color`: Color. Default: `[1,1,1,1]`.
- `anchor`: "top_left" or "top" or "top_right" or "left" or "center" or "right" or "bottom_left" or "bottom" or "bottom_right". Default: `"top_left"`. Where on the screen it is.
- `offset`: Vec2, in pixels. Default: `[0,0]`. From the anchor, right and down, on a screen with 1080 rows.
- `align`: "left" or "center" or "right". Default: `"left"`. How several lines are placed.
- `visible`: boolean. Default: `true`.

## Tables in fields of components

### AxisLocks

- `x`: boolean. Default: `false`.
- `y`: boolean. Default: `false`.
- `z`: boolean. Default: `false`.

### MaterialOverride

Replaces parameters of a material. Null keeps that of the material.

- `base_color`: Color?, from 0 to 1. Default: `null`. Also replaces the alpha of the material. The alpha mode stays, so alpha has no effect on opaque materials.
- `metallic`: number?, from 0 to 1. Default: `null`.
- `roughness`: number?, from 0 to 1. Default: `null`.
- `normal_strength`: number?. Default: `null`.
- `occlusion_strength`: number?, from 0 to 1. Default: `null`.
- `emissive`: Vec3?, from 0 to 1. Default: `null`.
- `emissive_strength`: number?, from 0 to 1e+06. Default: `null`.
- `alpha_cutoff`: number?, from 0 to 1. Default: `null`.

### ScriptEntry

A script, with values for its properties.

- `script`: asset path?. Default: `null`.
- `properties`: table. Default: `{}`. Values by name. Properties that are missing have their default.
