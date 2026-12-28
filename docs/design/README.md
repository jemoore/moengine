# moengine design

Design for the engine described in [`requirements.md`](../../requirements.md). Status: **approved; implementation started** (milestone M0).

moengine is a C++20 static library with two executables on top: an **editor**, used by people and AI agents, and a **player**, which runs exported games and contains no editor code.

| Document | Covers |
|---|---|
| [01 Architecture](01-architecture.md) | Modules, repository layout, dependencies, main loop, ECS, reflection, errors, threading |
| [02 Renderer](02-renderer.md) | NVRHI and device setup, frame passes, PBR, IBL, shadows, SSAO, tonemapping |
| [03 Assets, scenes and export](03-assets-scenes-export.md) | glTF and HDRI import, scene and prefab files, packaging a game |
| [04 Gameplay](04-gameplay.md) | Components, physics, audio, input, game UI, full Lua API |
| [05 Editor and agent control](05-editor-and-agents.md) | Command system, editor UI, gizmos, MCP tools |
| [06 Quality and workflow](06-quality-and-workflow.md) | Tests, showcase project, CI, code style, `AGENTS.md`, skills |
| [07 Implementation plan](07-implementation-plan.md) | Milestones with exit criteria, risks |

## The three ideas that shape everything

1. **One reflection registry.** Each component is described once, in C++. The inspector, scene files, Lua access, agent tools, reference docs and coverage tests are all driven by that description. Adding a component cannot leave one of them behind.
2. **One command path for edits.** The editor UI and AI agents change projects through the same undoable commands. If a person can do it in the editor, an agent can do it, and vice versa.
3. **Everything runs headless.** The editor, the player and the renderer all work without a window. That is what makes automated testing and unattended agent work possible.

## Key decisions

| # | Decision | Why | Rejected |
|---|---|---|---|
| D1 | Separate `moengine-editor` and `moengine-player` executables | The player cannot ship editor code it never links | One executable with the editor stripped by build flags: more configurations to test |
| D2 | C++20, no modules, no exceptions in engine code | This is what the Google style guide specifies | C++23 |
| D3 | Vulkan only, through NVRHI; MoltenVK on macOS | One backend to test. Meets "Vulkan primarily on all platforms" | Adding D3D12 on Windows: possible later, since NVRHI supports it. SDL3 GPU was the fallback, not needed after the test in M1 (07) |
| D4 | Slang for shaders, compiled to SPIR-V at build time | Official binaries for all three platforms, HLSL-like syntax | DXC: its releases have no macOS binary |
| D5 | EnTT for entity storage, behind our own `Scene` API | Mature and fast; the wrapper keeps it replaceable | Writing our own ECS |
| D6 | Jolt for physics | Stable, deterministic, includes a character controller | Bullet, PhysX |
| D7 | Lua 5.4 through a small binding layer of our own | Bindings come from the registries, so we need little code and get coverage checks | sol2: heavy templates duplicating what the registry does |
| D8 | Forward renderer with a depth and normal pre-pass | Simple, supports MSAA and transparency, provides what SSAO needs | Deferred: more passes and bandwidth, no MSAA |
| D9 | JSON scene files with stable IDs | Readable diffs, easy for agents to inspect | Binary scenes (used only in exported packages) |
| D10 | Agent control over MCP | Claude and other agents can connect without custom glue | A bespoke protocol only |

## macOS check already done

NVRHI documents support for Windows and Linux only, which made macOS the biggest risk in the chosen stack. It was tested on 2026-12-28 on an Apple M5 running macOS 27.2.1:

- NVRHI commit `648f745` and its Vulkan backend compiled **unmodified** with Apple clang 21.
- A test program created a device on MoltenVK 1.4.2, cleared a 16-bit float texture, copied it back and read the exact expected values, with no messages from the NVRHI validation layer.
- MoltenVK reported dynamic rendering, synchronization2, timeline semaphores, descriptor indexing and BC texture compression as available. **Geometry shaders are not available**, so the design uses none.

The go/no-go test in milestone M1 (07) then covered presenting to a window, compute, shadow maps, MSAA, a full frame workload and memory. It passed, so **NVRHI stays**.

## Requirements coverage

| Requirement | Where |
|---|---|
| Windows, macOS, Linux; stable and deployable | 01 §2, 03 §6, 06 §4 |
| Unit tests, automated testing | 06 §1–4 |
| Test scene covering every feature, component and script function | 06 §3 |
| `AGENTS.md` and skills | 06 §6 |
| Google C++ style, review before commit | 06 §5 |
| Static core library, editor, ECS | 01 §1, §5; 05 |
| Game export without editing | 03 §6 |
| Editor fully controllable by AI agents | 05 §4–6 |
| glTF meshes, materials, textures | 03 §3 |
| Gizmos | 05 §3 |
| PBR, HDRI lighting, soft shadows, SSAO, HDR and tonemapping | 02 §4–8 |
| Physics, authored in editor and controlled by script | 04 §2, §7 |
| Lua: control entities and components, create, destroy, spawn prefabs | 04 §6–7 |
| Audio with miniaudio | 04 §3 |

## Additions beyond the requirements

- **On-screen text and images** (04 §5). A game like Tetris needs a score and a "game over" message.
- **Save data API** (04 §7). Scripts have no file access, so high scores need a safe route.
- **Script-generated input** in the agent tools (05 §4). An agent has to play its game to check that it works.

## Not in version 1

Skeletal animation (first feature after 1.0), particles, terrain, networking, in-game (player-facing) UI layout tools, reflections beyond image-based lighting, bloom, global illumination, mobile and console. The glTF importer reports skins and animations as unsupported instead of dropping them silently.

## Settled

- **Repository:** `github.com/jemoore/moengine`.
- **Macs:** Apple Silicon only. Intel Macs are not supported.
- **Skeletal animation:** not in 1.0, first feature after it. The groundwork that 1.0 must include is in 07, "After 1.0".

## Questions for you

These don't block the early milestones, and each has a default.

1. **Signing.** Distributing on macOS without security warnings needs an Apple Developer ID; Windows needs a code-signing certificate. *Default: exports are ad hoc signed on macOS and unsigned on Windows, with a setting for real credentials.*
2. **Engine license.** Needed before anything is made public. *Default: all rights reserved.*
