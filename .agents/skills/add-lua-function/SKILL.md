---
name: add-lua-function
description: Add or change a function, property or constant that Lua scripts can use in moengine.
---

# Add a Lua function

1. Add it to the table in `docs/design/04-gameplay.md`, section 7, which is the
   contract for scripts.
2. Register it with `FunctionRegistry`: `Add("Module.name", ...)`,
   `Add("Type:name", ...)` for methods, or `AddProperty`. Math and scenes are in
   `engine/script/src/`, everything else in `engine/runtime/src/*_functions.cc`.
3. Write the text for people who write scripts: what it does, units, and what
   happens at the edges. It appears in the reference.
4. Follow the binding rules in section 6 of the same document:
   - Take and return types with a `ScriptType`. Never use Lua's own functions.
   - Return `Status` or `StatusOr` for anything a script can do wrong. A script
     can pass any value, such as NaN, a destroyed entity or a huge number.
   - Use `ScriptOptions` for tables with options, so that wrong names are
     errors.
   - The result must be the same in each run with the same inputs.
5. Test it in C++, including the errors: `game_test.cc` for the runtime, or the
   tests of `script`.
6. Add a check with its full name, such as `"Physics.raycast"`, to a script in
   `tests/projects/feature_showcase/assets/scripts/`. `FeatureShowcasePlayTest`
   lists functions without one. Only what scripts cannot see, such as the title
   of the window, is checked in the test itself.
7. Update the reference:
   `MOENGINE_UPDATE_GOLDENS=1 ctest --preset debug -R ScriptReference`.
