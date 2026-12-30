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
