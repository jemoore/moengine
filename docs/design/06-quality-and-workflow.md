# 06 Quality and workflow

## 1. Principles

- A feature is finished when it has tests, documentation from the registry, and a place in the showcase project.
- Tests are deterministic: fixed steps, seeded random numbers, no sleeping, no network.
- Fuzz tests run a short, fixed sequence with all others. `MOENGINE_FUZZ_ITERATIONS=1000000` searches for longer, and each `MOENGINE_FUZZ_SEED` searches elsewhere. The `coverage` preset runs fewer, because counting makes them slow, and only the other presets are meant to find crashes.
- A flaky test is a bug. It is fixed or removed, not retried.
- Every bug fix comes with a test that fails without it.

## 2. Kinds of test

All use GoogleTest and run through CTest.

| Kind | Covers | GPU |
|---|---|---|
| Unit | Each module alone. Largest group; the whole set should finish in under 30 seconds | No |
| Integration | Real engine, headless: scene, physics and scripts together; import; package round trips | Some |
| Render | Numerical checks from 02 §11, plus golden images | Yes |
| Editor | Every command: success, invalid input, undo, redo | Some |
| UI | Main editor workflows driven through ImGui's input queue: gizmo drag, inspector edit, play and stop | Yes |
| Export | Export, launch, step, exit cleanly | Yes |
| Fuzz | Scenes and prefabs, cooked formats and packages with right checksums, glTF import, PNG, JPEG and HDR images, sounds, fonts, JSON-RPC messages | No |
| Performance | Benchmark scenes against the budgets in 02 §10 | Yes |

**Sample models.** 25 models from the Khronos glTF samples are in `editor/tests/gltf_samples/`. A text file for each describes the expected import: hierarchy, components, materials, and for meshes triangles, area, bounds and average vertex data. When they were added, a separate program that reads the files on its own confirmed the values. Golden images of the models are in `engine/renderer/tests/golden/gltf/`. Many of these models show whether they are drawn correctly, for example with a check mark next to a sample.

**Golden images.** Each scene renders at 512×512. GPUs round differently and place edges a little differently, so a pixel counts as different only if no neighbor in the other image matches it within 8 of 255 levels, or within 16 for a pixel that blends the colors around it. More than 0.1% of such pixels is a failure. A failure saves the actual, expected and difference images. Goldens change only with an explicit command, and the new images are looked at in review. If one tolerance can't cover all drivers, there may be one golden set per platform.

**Coverage.** At least 85% of lines in `core`, `reflect`, `scene`, `script`, `assets` and the editor commands. Coverage is a floor, not evidence of quality.

## 3. Showcase project

`tests/projects/feature_showcase` is the test scene the requirements ask for. It is a real project that opens in the editor.

```
scenes/
  hub.scene.json        links to all areas
  rendering.scene.json  material grid, every light type, shadows, SSAO, HDRI, transparency
  physics.scene.json    each body type and collider, layers, triggers, character, queries
  audio.scene.json      spatial sounds, each file format, buses
  scripting.scene.json  calls every Lua function
  prefabs.scene.json    nesting, overrides, spawn and destroy
  ui.scene.json         text, images, anchors, clicks
```

Each area has Lua checks that report pass or fail on screen and to the test. The same scenes serve for viewing by eye and for automation: `moengine_play` runs them in a window, and `FeatureShowcasePlayTest` plays the whole game, from area to area, at several frame rates. Where an area asks the player for a key or a click, the test does it. Golden images show the menu, the rendering area and the UI.

**Completeness is enforced.** The registries know every component, field, Lua function and callback. The test fails and lists every field that no scene or prefab sets, and every function, property, constant and callback without a check that passed under its name:

```
Actual: { "Physics.sphere_cast" }
Add checks to the feature showcase.
```

What scripts cannot see, such as the title of the window, is checked by the test itself.

## 4. Continuous integration

GitHub Actions, on every pull request:

| Job | Platforms |
|---|---|
| Format, clang-tidy, layer check, license check | Linux |
| Build and test, debug and release | Windows x64, Linux x64, macOS arm64 |
| Address and undefined-behavior sanitizers | Linux, macOS |
| Thread sanitizer | Linux |
| Render tests, and drawing to a window | Linux and Windows using lavapipe, a software Vulkan driver; macOS with MoltenVK |
| Export of the showcase, run by the editor | All |
| Export templates, and games exported with them on machines without development tools (`.github/workflows/exports.yml`) | Ubuntu 22.04 and 24.04, Debian 12, Fedora, Windows Server Core, macOS |

Every night (`.github/workflows/nightly.yml`): longer fuzzing with another sequence each time, and `tools/soak.py`, which works in the editor and runs an exported game for an hour on each platform. It fails if the memory of one of them still grows, or if anything reports an error. Performance cannot be measured there, so the benchmark is part of each release ([release.md](../release.md)).

Checked at M1: lavapipe supports every feature we require so far, and GitHub's hosted macOS runners give MoltenVK a usable Metal device. `tools/install_software_vulkan.py` installs lavapipe on the Windows runners. Software rendering can't measure performance, so benchmarks need real hardware.

Sanitizer reports from inside a graphics driver are suppressed in `engine/renderer/tests/sanitizer_suppressions.cc`, as narrowly as possible and with a reason. The tests of the games in `examples/` do not run with sanitizers or while measuring coverage, which make them too slow; those of the showcase do.

## 5. Code style and review

[Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html), enforced by `clang-format` (Google preset) and `clang-tidy`. Points that matter most here:

- C++20 without modules. No exceptions or RTTI use in engine code.
- `snake_case` files with `.cc` and `.h` extensions, `PascalCase` types and functions, `snake_case_` members, `kConstant`.
- Ownership through `std::unique_ptr`; `std::shared_ptr` only where ownership really is shared. `std::span` and `std::string_view` for parameters.
- No global objects with non-trivial constructors or destructors.
- Comments explain why. Public headers document every function.

Before each commit:

1. `python3 tools/check.py`: format, lint, layers, licenses, build, unit tests.
2. Run the integration and render tests the change affects.
3. Review the full diff against the checklist: correctness, error paths, lifetime, threads, tests, docs, naming, leftover debug code.
4. Fix what was found and repeat from step 1.
5. Commit one logical change, with a message that explains the reason.

`main` is always releasable. Changes arrive through pull requests with passing CI. Versions follow semantic versioning, and scene or package format changes need a migration and a test with a file from the previous version.

## 6. `AGENTS.md` and skills

Created at M0 and updated with the code. `AGENTS.md` stays under about 200 lines and links to detail:

- What moengine is; module map and dependency rule
- Exact commands to configure, build, test, lint and run headless
- Hard rules: the binding rules, commands-only editing, no `Scene` access off the main thread, no reading outside the working directory
- Definition of done, and the review checklist
- Where the design documents are, and that they must be updated when a decision changes

| Skill | Contents |
|---|---|
| `add-component` | Struct, registration, system, tests, showcase, migration |
| `add-lua-function` | Registry entry, binding rules, test, showcase assertion |
| `add-render-pass` | Shader, bindings, pass class, golden image, GPU timer |
| `add-editor-command` | Parameters, undo, tests, UI |
| `update-goldens` | When it is allowed, how to inspect differences |
| `debug-rendering` | Validation layers, captures, common NVRHI and MoltenVK problems |
| `review-changes` | Pre-commit review |
| `build-a-game` | Making a game through the MCP tools: work loop, testing, export |
| `release` | Versioning, templates, signing, notices |

CI runs the commands listed in `AGENTS.md` and the skills, so the instructions can't go stale unnoticed.
