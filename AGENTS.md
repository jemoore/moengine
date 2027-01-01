# moengine

A 3D game engine in C++20 for Windows, Linux and macOS (Apple Silicon): a static
library, an editor that AI agents can control fully, and a player for exported
games. Requirements: `requirements.md`. Design: `docs/design/README.md`.

**Status:** version 1.0. What `docs/reference/compatibility.md` promises stays the
same until 2.0, and a test checks it. `docs/release.md` has the steps for the next
release, and `CHANGELOG.md` what is new. `core`,
`reflect`, `scene`, cooked files in `assets`, the main loop and `Game`, which puts
everything together, in `runtime`, a window and input in `platform`, the GPU
device in `renderer`, rigid bodies and characters in `physics`, sandboxed Lua
scripts in `script`, sounds in `audio`, text and images in front of the scene in
`ui`, the import cache, importers, the commands that edit scenes and the MCP
server for agents in `editor/`, the window with its panels in `editor_ui/`, and
the player for exported games in `apps/player/` exist. `Renderer` draws lit
scenes with soft shadows and ambient occlusion, and loads assets in the
background. The plan and the exit criteria are in
`docs/design/07-implementation-plan.md`.

## Commands

Needs CMake 3.25+, Ninja, Python 3.10+ and a C++20 compiler (MSVC 2022,
Clang 17+, GCC 13+, or Xcode 16+). On Windows, use a Visual Studio developer
prompt.

```sh
# Lint tools, once
python3 -m venv .venv && .venv/bin/pip install -r tools/requirements.txt

cmake --workflow --preset debug      # configure, build and test
python3 tools/check.py               # everything required before a commit
python3 tools/check.py --fix         # the same, fixing format and notices
ctest --preset debug -R core.Uuid    # some tests only
build/debug/engine/renderer/moengine_cube   # a lit cube in a window
build/release/engine/renderer/moengine_render_benchmark   # GPU time per pass
build/debug/editor/moengine_play tests/projects/feature_showcase   # play a project
build/debug/apps/editor/moengine-editor --project tests/projects/feature_showcase   # the editor
build/debug/apps/editor/moengine-editor --mcp-attach   # let an agent join that window
build/debug/apps/editor/moengine-editor export --project tests/projects/feature_showcase --out build/export
build/debug/apps/editor/moengine-editor --help   # run commands, or serve an agent
python3 tools/soak.py                # one hour of work, watching memory; needs release
python3 tools/graphics_probe.py      # full GPU check; opens a window, 10 minutes
```

Presets: `debug`, `release`, `asan` (with UBSan), `tsan`, `coverage`, and
`template`, which only builds the player for exported games. Run `asan`
after changing memory handling or parsing, and `tsan` after changing threading.

Linux also needs `xorg-dev libwayland-dev libxkbcommon-dev`. GPU tests skip
without a Vulkan 1.3 driver; set `MOENGINE_REQUIRE_GPU=1` to make that a failure.

## Layout

| Path | Contents |
|---|---|
| `engine/<module>/` | `include/moengine/<module>/`, `src/`, `tests/` |
| `editor/` | The same, for code that must not be in exported games, such as importers |
| `editor_ui/` | The same, for the editor's window. The only place for Dear ImGui |
| `apps/editor/` | The program `moengine-editor` |
| `apps/player/` | The program in exported games. Links nothing of the editor |
| `shaders/`, `engine/*/tests/shaders/` | Slang sources, embedded by `moengine_target_shaders` |
| `tests/projects/feature_showcase/` | A game that uses and checks every feature |
| `examples/` | Games built only with the tools for agents. Their tests run with ours |
| `cmake/dependencies.json` | Every third-party library, pinned by hash |
| `tools/` | Checks |
| `docs/design/` | Design. Update it in the same change when a decision changes |
| `docs/reference/lua.md` | Everything scripts can use. Generated; `ctest -R ScriptReference` with `MOENGINE_UPDATE_GOLDENS=1` updates it |
| `docs/reference/guide.md` | How to build a game, for agents that use the editor |
| `.agents/skills/` | Step-by-step guides for common tasks |

Modules include only from layers below them. `tools/check_layers.py` defines the
order and enforces it.

## Rules

- Do not read or copy code from outside this directory.
- Follow the Google C++ Style Guide. `clang-format` and `clang-tidy` settle
  formatting and naming.
- No exceptions in our code. Return `Status` or `StatusOr<T>`. Wrap calls to
  libraries that throw, and convert at that point.
- `MO_CHECK` is for programmer errors only. Files, scripts, devices and users
  can never trigger it.
- No singletons and no global state. Pass dependencies in.
- No hand-written threads; use `JobSystem`.
- Read and write project files through `FileSystem`, never directly.
- Parse and write JSON with `ParseJson` and `WriteJson`.
- Comments explain why. Public headers document each function.
- Never weaken a test, warning or check to make something pass.

## Done means

1. Tests cover the behavior, including errors. A bug fix has a test that failed
   before it.
2. `tools/check.py` passes, plus `asan` or `tsan` where relevant.
3. You reviewed the whole diff with the `review-changes` skill.
4. Design documents and this file still match the code.

Work on a branch and merge by pull request with passing CI. Do not push to
`main`.

## Skills

| Skill | Use it when |
|---|---|
| `.agents/skills/review-changes/SKILL.md` | Before every commit |
| `.agents/skills/add-module/SKILL.md` | Adding an engine module |
| `.agents/skills/add-dependency/SKILL.md` | Adding or updating a library |
| `.agents/skills/add-component/SKILL.md` | Adding or changing a component or its fields |
| `.agents/skills/add-lua-function/SKILL.md` | Adding or changing what scripts can call |
| `.agents/skills/add-render-pass/SKILL.md` | Adding a step to the renderer |
| `.agents/skills/update-goldens/SKILL.md` | A golden image test fails, or a picture is meant to change |
