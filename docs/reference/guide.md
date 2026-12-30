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

1. `engine.describe` with the names of components returns all their fields.
2. `scene.create` or `scene.open`.
3. `edit.batch` with several `entity.create`. The ID of an earlier entity can be
   used as parent with `{"$result": 0, "field": "entity"}`.
4. `scene.tree` and `entity.get` show what is there.
5. `scene.save`. Nothing is saved before that.

Every edit can be taken back with `edit.undo`. A command that fails has changed
nothing.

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
