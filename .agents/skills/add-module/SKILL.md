---
name: add-module
description: Add a new engine module to moengine. Use when creating a directory under engine/.
---

# Add a module

1. Find the module and its layer in `docs/design/01-architecture.md`, section 1.
   If it is not there, update the design first.
2. Create `engine/<name>/include/moengine/<name>/`, `src/` and `tests/`.
   Copy `engine/core/tests/.clang-tidy` into the new `tests/`.
3. Write `engine/<name>/CMakeLists.txt`, using `engine/core/CMakeLists.txt` as
   the example. Third-party libraries go in `PRIVATE_DEPENDS` unless the design
   allows them in public headers.
4. Add the module to `engine/CMakeLists.txt`, in layer order, both as a
   subdirectory and in the `moengine` target.
5. Make sure `tools/check_layers.py` lists it at the right level.
6. Header guards: `MOENGINE_<NAME>_<FILE>_H_`. Everything is in namespace
   `moengine`.
7. Update the status line in `AGENTS.md`, then run `python3 tools/check.py`.
