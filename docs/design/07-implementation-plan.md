# 07 Implementation plan

Each milestone ends with working, tested software on all three platforms. The next one starts only when every exit criterion is met. The showcase project, documentation and skills grow with each milestone.

## Milestones

### M0 Foundation
Repository, CMake presets, pinned dependencies, CI, lint, `AGENTS.md`, first skills. `core`: `Status`, logging, IDs, math helpers, JSON, job pool, virtual file system.

**Done when:** a clean checkout builds and passes tests on all platforms with one documented command; sanitizers are clean.

### M1 Window and GPU
`platform`, `GraphicsDevice` in windowed and offscreen modes, shader pipeline, image capture and comparison. Settles the open questions about MoltenVK and CI.

**Done when:** a lit, textured cube renders in a window and offscreen on all platforms, including a compute pass; resizing and minimizing work; golden tests run in CI; no validation errors; the go/no-go decision below is recorded in the README.

#### Go/no-go: NVRHI on macOS

NVRHI doesn't list macOS as supported, so it has to prove itself here, before the renderer is built on it. The probe is a small program using only `GraphicsDevice` and NVRHI. It runs first in M1, on Apple Silicon, with Windows and Linux as reference.

| # | Check | Pass |
|---|---|---|
| 1 | Present to a window; resize, minimize, change display scale, go full screen | 10 minutes with no crash, hang or validation error |
| 2 | Compute writing textures and buffers that graphics then reads | Exact expected values |
| 3 | Depth texture array as 4 shadow cascades, comparison sampling | Exact expected values |
| 4 | 4× MSAA on RGBA16F, color resolve, reading depth sample 0 in a shader | Exact expected values |
| 5 | Cubemap with mips, written by compute and sampled by level | Values within float16 precision |
| 6 | Reversed depth, instancing, alpha blending | Exact expected values |
| 7 | GPU timers around each pass | Non-zero, grow with the work, and agree with wall-clock time |
| 8 | Synthetic load: 1,000 draws, 500k triangles, 4 shadow passes, 4× MSAA at 1080p | Under 13 ms GPU time on M1-class hardware; scaled estimate if only newer hardware is available |
| 9 | Create and destroy resources for 10,000 frames | No memory growth |

**Go:** checks 1–6 and 9 pass, with at most small, understood patches to NVRHI that we keep in the repository. Failures in 7 or 8 need a written workaround.

**No-go:** any of 1–6 or 9 fails and the cause is in NVRHI or MoltenVK with no contained fix, or 8 misses its limit with no realistic way to meet it. We then switch to SDL3 GPU before starting M2.

The probe stays in the test suite and runs whenever NVRHI or MoltenVK is updated.

**Result, 2026-12-28: go.** Apple M5, macOS 27.2.1, MoltenVK 1.4.2, unpatched NVRHI:

| # | Result |
|---|---|
| 1 | 48,205 frames in 10 minutes with 2,268 resizes, plus full screen and minimizing: no errors. Changing display scale was not tested; it needs a second display |
| 2–6 | Every pixel and value as expected |
| 7 | Timers grow with the work; 3.13 ms per frame against 3.17 ms of wall-clock time |
| 8 | 3.13 ms median, 3.4 ms at the 95th percentile. No M1 was available. It would have to be more than 4 times slower to miss the limit |
| 9 | 74 MB after 2,000 frames, 76 MB after 6,000 and 10,000 |

Checks 2–6 also pass on Linux with lavapipe and on GitHub's hosted Macs. Windows runs them with lavapipe as well.

#### Fallback: SDL3 GPU

Not needed, kept for reference.

SDL3 officially supports macOS through native Metal, and uses Vulkan or D3D12 elsewhere. Checked against the SDL 3.4.22 header, switching would mean:

| Area | Change |
|---|---|
| Window, input | SDL3 replaces GLFW, so there is one platform library |
| macOS | MoltenVK is no longer needed |
| Shaders | Slang must also produce Metal shaders, with SDL's binding layout. Windows and Linux stay on Vulkan and SPIR-V |
| GPU timers | Not offered by SDL. The profiler shows CPU time only, and GPU budgets are measured with external tools |
| SSAO with MSAA | SDL has no multisample depth resolve, so a separate single-sample depth and normal pass is added |
| Uniforms | 4 uniform slots per shader stage; per-draw data moves to storage buffers |

The fallback must pass the same probe, except check 7 and the depth part of check 4, before M2 begins. It also departs from the requirements, which name GLFW and NVRHI, so **the owner approves the switch**.

### M2 Scene and reflection
Type registry, `Scene`, hierarchy, serialization, migrations, prefabs with overrides, main loop with `Step`.

**Done when:** every component survives save and load unchanged; saving twice gives identical bytes; nested prefabs with overrides pass; fuzzing scene files finds no crashes.

### M3 Assets
Import pipeline and cache, glTF, textures, materials, HDRI processing, live re-import.

**Done when:** a chosen set of Khronos glTF sample models imports and matches goldens (descriptions in text, and images since M4); damaged files give errors, never crashes; a second import does no work.

### M4 Renderer
Full PBR, IBL, lights, cascaded and local soft shadows, SSAO, MSAA, tonemapping, GPU timers.

**Done when:** all checks in 02 §11 pass; budgets in 02 §10 are measured on real hardware and met, or revised with reasons.

**Result, 2026-12-29: done.** All checks pass. The budgets are measured on an Apple M5 and revised; for an M1 there is only an estimate, just within the total, and 8 shadowed local lights would exceed it (02 §10).

### M5 Gameplay
Physics, Lua with `FunctionRegistry`, input, audio, UI, save data, hot reload.

**Done when:** every function in 04 §7 has a passing assertion in the showcase; the sandbox tests pass; two runs with the same inputs give the same state.

### M6 Editor
Commands with undo, all panels, gizmos, play mode, MCP server in headless and attached modes.

**Done when:** a scene can be built by hand from nothing to playing; every command has undo tests; the UI makes no changes outside commands; an MCP client can use every tool.

### M7 Export and proof
Packaging, templates, export for all platforms, signing hooks. Then the real test: an agent builds Tetris.

**Done when:**
- Exported showcase and Tetris run on clean machines with no development tools installed.
- An agent builds Tetris from a one-line request with MCP tools only, no help, including movement, rotation, line clearing, scoring, game over, restart, and its own tests.
- The same agent builds a second, different game, a 3D physics game, showing the tools aren't tuned to Tetris.

**State:** done, with one difference. Both games in `examples/` were built with MCP tools only, but by the agent that also wrote the engine. Another agent, which had not seen the code, then got the request "Build me a game like Tetris" and nothing else. It built, tested and exported a complete game without help. Its context did include `AGENTS.md`. It was not asked for a second game, so the 3D physics game is only the one in `examples/`. Building all three showed what was missing: meshes and sounds in a new project, the names of keys, assets by path alone, and hiding elements of the UI.

### M8 Release 1.0
Soak and performance runs, security pass over all parsers, API review and freeze, documentation, notices.

**Done when:** a one-hour soak shows no memory growth; no known crash or data-loss bugs; the release checklist is complete.

## After 1.0

### 1.1 Skeletal animation
glTF skins and animation clips, a `SkinnedMeshRenderer` and an `Animator` component, clip playback and cross-fading, Lua control, animation events, preview in the editor. Morph targets follow separately.

**Groundwork in 1.0**, so that this adds to the engine without reworking it:

- **Mesh format (M3):** the cooked mesh header is versioned and lists its vertex streams, so joint indices and weights can be added as another stream.
- **Importer (M3):** node names and hierarchy are kept, with stable sub-asset IDs, so re-importing a character later adds its skeleton without breaking references.
- **Renderer (M4):** the shadow, depth and opaque passes take their vertex buffers from the draw item (`DrawBatch`) instead of directly from the mesh asset. A compute pass before the shadow pass can then write skinned vertices, and all later passes work unchanged.
- **Main loop (M2):** system order has a defined place for animation: after `on_update`, before world transforms are computed.

No unused animation code is written in 1.0.

## Order of work

M0 → M1 → M2 is strictly sequential. After M2, the asset and renderer track (M3 → M4) and gameplay (M5) are independent. M6 commands can start after M2, with panels following the features they show. M7 needs everything.

A basic MCP server with `scene.*`, `play.step` and `view.screenshot` should be brought forward to right after M3. The agents building the engine can then see and check their own work.

## Risks

| Risk | Impact | Response |
|---|---|---|
| NVRHI doesn't officially support macOS | It may fail under real use, or an update may break it | Basic operation verified (see README). Go/no-go test in M1 with SDL3 GPU as fallback. Pin the commit, run macOS CI on each update, isolate it behind `GraphicsDevice`, keep patches in the repository if needed |
| MoltenVK differs in behavior or speed | Visual bugs, missed budgets on Mac | Test on macOS from M1; measure at M4; use the same shaders everywhere |
| CI runners lack a usable GPU | Rendering regressions slip through | Check at M1; software Vulkan or a self-hosted Mac |
| Soft shadows with SSAO and MSAA exceed the budget | Low frame rate on older GPUs | Quality presets; half-resolution SSAO; fewer samples |
| No temporal filtering, so sampled shadows and SSAO show noise | Lower image quality | Blur passes and fixed noise patterns; consider temporal anti-aliasing after 1.0 |
| Golden images differ between GPUs | Unreliable tests | Perceptual tolerance; prefer numerical checks |
| Agent tools look complete but aren't | Agents get stuck | Begin using MCP early; the unaided games in M7 decide |
| Scope growth | Never reaches 1.0 | The "Not in version 1" list; additions replace something of equal size |
