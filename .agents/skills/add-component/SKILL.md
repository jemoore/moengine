---
name: add-component
description: Add or change a component of moengine entities. Use for new components, new fields, and fields that change their name or meaning.
---

# Add a component

1. Write the struct in `components.h` of its module. It is plain data: behavior
   belongs in a system, and runtime objects in maps that the system owns.
2. Register it in the module's `Register...Components`, with `Doc`, `Range` and
   `Unit`. The inspector, scene files, Lua and agents all use this description.
   A new module also belongs in `RegisterEngineComponents` in
   `engine/runtime/src/game.cc`.
3. Write or extend the system that uses it. Values come from files and scripts:
   the range is checked, but handle missing assets and entities.
4. Test the behavior in the module's `tests/`, including wrong values.
5. Set every field to something other than its default in a scene of
   `tests/projects/feature_showcase/scenes/`. `FeatureShowcaseTest` lists what is
   missing. Run it with `MOENGINE_UPDATE_GOLDENS=1` to store the file as the
   editor would, and fill in the IDs of assets that you gave by path.
6. Changing saved data: raise the version in `Component<T>(name, version)` and
   add a migration with a test. Adding a field with a default needs neither.
7. Update the table in `docs/design/04-gameplay.md` or `02-renderer.md`, and
   `docs/reference/lua.md` with
   `MOENGINE_UPDATE_GOLDENS=1 ctest --preset debug -R ScriptReference`.
