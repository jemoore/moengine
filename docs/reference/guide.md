# Guide

How to build a game with the editor's commands.

## Basics

- A project is a folder with `project.json`, scenes in `scenes/` and everything
  else in `assets/`.
- A scene is a tree of entities. An entity has a name, tags, a Transform and any
  other components. Components are plain data. Behavior comes from Lua scripts.
- To show anything, a scene needs an entity with a Camera, and light: a
  DirectionalLight, or an Environment with a sky.

## Conventions

- +Y is up. Cameras and lights look along -Z. Distances are in meters.
- Models in glTF files usually face +Z, which is backward for an entity.
- Rotations can be given as angles in degrees, `[pitch, yaw, roll]`. To look down
  at an angle of 45 degrees, use `[-45, 0, 0]`.
- Colors are linear RGB, not sRGB: a medium gray is about 0.2, not 0.5.
- A Transform is relative to the parent.
- Game logic runs at 60 steps per second, whatever the frame rate.

## Steps

1. `project.create`, or `project.open`. Both open the first scene.
   `scene.create` adds others.
2. `engine.describe` with the names of components returns all their fields.
3. `edit.batch` with several `entity.create`. The ID of an earlier entity can be
   used as parent with `{"$result": 0, "field": "entity"}`.
4. `scene.tree` and `entity.get` show what is there.
5. `scene.save`. Changes to the scene are not saved before that. Files such as
   scripts and materials are written at once.
6. `project.set_settings` says which keys mean what, which scene is the first, and
   which physics layers there are.
7. `project.validate` finds mistakes such as missing assets.

Every edit can be taken back with `edit.undo`. A command that fails has changed
nothing.

## Assets

- `asset.list` shows what there is. Its `asset` values go into components as they
  are. A path such as `models/crate.glb#mesh/Crate` names one of several assets
  in a file.
- `material.create` makes a material for the component MeshRenderer.
- `asset.import` copies a model, texture, sound, font or environment into the
  project.
- `environment.fetch_polyhaven` downloads a sky with its light from Poly Haven,
  for the component Environment.
- Changes to files are not part of the undo history. `asset.restore` brings back
  what `asset.delete` has deleted.

## Prefabs

Use a prefab for everything that exists more than once, such as enemies, or that
scripts create with `Scene.spawn`.

1. Build one with `entity.create`, then call `prefab.create`.
2. `prefab.instantiate` adds more, which can differ from it.
3. To change all of them, change one instance and use `prefab.apply_overrides`.

## Scripts

`script.write` creates a Lua file and returns the asset for the component Script:

```lua
local Mover = {
  properties = { speed = { type = "float", default = 2, doc = "In m/s." } },
}

function Mover:on_update(delta)
  local x = Input.axis("move_x")
  self.entity.Transform.position =
      self.entity.Transform.position + Vec3(x * self.speed * delta, 0, 0)
end

return Mover
```

- Each entity has its own `self`. Values that belong to one object go there.
- Global variables do not exist. A file that returns a table can be used by
  others with `require`.
- `docs.read` with "Lua: Callbacks" lists the functions that the engine calls, and
  `docs.search` finds everything else.

## Playing

1. `play.start` runs a copy of the scene. Edits need not be saved.
2. `input.sequence` presses buttons and runs the game, and `play.step` only runs
   it. Both return what was logged, with errors of scripts.
3. `play.entity` and `play.eval` tell whether the game did the right thing.
   `view.screenshot` tells whether it looks right.
4. `play.stop`. To see edits, start again. Changes of scripts show at once.

The game stands still between commands, and the same input always gives the same
result.

## Testing

Tests show later that a change broke nothing. Write them with `script.write` to
files whose names end with `_test.lua`, and run them with `test.run`:

```lua
local Tests = {}

function Tests.jumping_reaches_the_ledge(t)
  local player = Scene.find("player")
  t:step(30)
  t:tap("jump")
  t:step(60)
  t:near(player.Transform.position.y, 2, 0.1)
end

function Tests.coins_give_points(t)
  t:load("scenes/level2")
  t:axis("move_x", 1)
  t:step(120)
  t:equal(Scene.find("player"):script("player").score, 1, "the score")
end

return Tests
```

- Each test has its own game. It begins in the start scene, as it was saved, and
  only moves on when the test says so.
- `t:step(frames)` runs the game, for one frame by default. `t:load(scene)`
  changes the scene.
- `t:tap(name, frames)` holds an action or button, for one frame by default, and
  runs one more after releasing it. `t:press(name)` and `t:release(name)` run
  none. `t:axis(name, value)` moves an axis.
- `t:check(condition, message)`, `t:equal(actual, expected, message)`, which also
  compares what is in tables, and `t:near(actual, expected, tolerance, message)`
  for numbers and vectors. `message` is optional, and the tolerance is 0.001 by
  default.
- `t:has_quit()` tells whether a script has ended the game.
- A test also fails if the game logs an error.

## Exporting

`export.run` makes a game that runs without the editor, in the directory
"export" of the project: a program, and an archive of it to give to others. It
fails if the project has errors, and runs the game for two seconds to see that it
works. `export.platforms` lists what it can export for.

- The name, version, icon and window come from `project.set_settings`. Saved data
  is stored by the name of the game, so a new name means an empty save.
- Only the scenes and assets that the game needs are included: what the start
  scene refers to, and every path in a script, even if it is only the beginning
  of one as in `"audio/step" .. number`. Look at `left_out` in the result. If a
  script needs something in it, add that to "always_include" of the setting
  "export": `{"export": {"always_include": ["audio/music"]}}`.
- `export.smoke_test` runs the exported game again, for as long as you like.
- The setting "icon" of "export" is a square PNG file in the project, best with
  1024 x 1024 pixels: `{"export": {"icon": "icon.png"}}`.
- Systems warn players of downloaded games that are not signed. That needs a
  certificate, which only the user can get: from Apple for macOS, and from a
  certificate authority for Windows. Each system can only sign its own games. Set
  `certificate`, and for macOS `notary_profile`, if the user has told you them.
- An app for macOS has to be exported on a Mac to be started by others.
