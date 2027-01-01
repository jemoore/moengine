# 05 Editor and agent control

## 1. Structure

```
 Dear ImGui panels ──┐
 Command line ───────┼──▶ CommandRegistry ──▶ EditorSession ──▶ project, scene, engine
 MCP / JSON-RPC ─────┘       validate            undo history
```

`EditorSession` holds the complete editor state and has no dependency on ImGui. The window is one client of it; an agent is another. UI code may read the session but can change it only through commands. The compiler enforces this, since the UI only gets a constant editor.

## 2. Commands

```cpp
registry.Add<ComponentRequest, EntityChanged>(
    "component.set", CommandKind::kEdit,
    "Sets fields of a component. Fields not listed are unchanged.", SetComponent);
```

- Parameters and results are reflected structures, so JSON Schemas are generated.
- A command is a read, an edit or an action. Only edits may change the scene, and each is one undo step. If a command fails, everything it did is taken back. Actions, such as saving, cannot be undone and are not allowed in a batch. Two commands for prefabs do both: they are an undo step for the scene, but the file that they write stays.
- `SceneEditor` is the only way to change the edited scene. It records exactly what changed: components before and after, and for entities that were added, removed or moved, an `EntitySnapshot` with everything below them. A snapshot also keeps what no file could hold, such as links to prefabs that are missing.
- The history refers to entities by ID and has 1,000 steps. It belongs to the open scene.
- `edit.batch` runs several commands as one undo step. If any fails, all are rolled back. A command can use the results of earlier ones: `{"$result": 0, "field": "entity"}` stands for the entity that command 0 created.
- Rotations can be given as angles in degrees, `[pitch, yaw, roll]`, instead of quaternions.
- `scene.save` refuses to overwrite a file that another program has changed since it was opened, unless told to.
- Errors carry a code, a message, the path of the bad value and, where possible, a suggestion: `unknown field "colour" on PointLight; did you mean "color"?`
- Commands run on the main thread between frames, so they never see a half-updated scene.

## 3. Editor window

The window is the module `editor_ui`, on top of `editor`, which knows nothing about it. `ImGuiHost` feeds ImGui with input events and turns what it draws into a `Canvas` for the renderer (02 §3). It needs neither a window nor a GPU, so tests can click, drag and type like a user.

`EditorUi` gets a `const Editor&` and one function that runs commands, so the compiler rejects any other change. Commands are collected while a frame is drawn and run afterwards. While the user drags a value, each command replaces the one before by undoing it first. So the scene follows at once, all of it is one undo step, and what an agent does meanwhile is never undone. Selected entities belong to the window; commands always name what they change.

| Panel | Function |
|---|---|
| Viewport | Scene view, gizmos, selection by click, orbit and fly camera |
| Hierarchy | Tree, drag to reparent, create, duplicate, delete, search |
| Inspector | Generated from reflection, supports multiple selection, shows prefab overrides |
| Assets | Browse, import by drag and drop, thumbnails, import settings |
| Console | Filtered log; click a script error to see the line in the file |
| Profiler | CPU and GPU time per system and pass |
| Toolbar | Play, pause, step, save, export |

**Gizmos** (ImGuizmo): move, rotate and scale; world or local space; snapping; multiple selection. One drag is one undo step. Collider shapes, light ranges and camera views of selected entities have wireframes. A click on a part of a prefab selects the whole prefab first, and the next click the part. The camera of the view belongs to the window, not to the scene.

**Selection** renders entity IDs to a small offscreen target under the cursor, so alpha-tested materials are picked correctly.

**Unsaved changes:** opening something else and closing the window ask first. Commands get `discard_changes` only if the user chose that, so an edit that an agent makes while a dialog is open is not lost.

**Assets** can be dragged into the 3D view, where they land on the ground under the pointer, and to fields that take their type. Files from outside are dropped on the window and copied to the directory for their kind, such as `textures/`. Changes to a material apply at once; import settings have a button, because importing can take long. When the window comes to the front again, files that other programs changed are imported.

**Prefab overrides** have a mark in the inspector, which reverts the field when clicked. Instances have a name, position and rotation of their own, so those are not marked. Components that the instance removed can be restored, and the whole instance can be applied to the prefab, reverted or unpacked.

**Scripts** are shown at the line of an error, but only for reading. The editor never opens files of a project in other programs, because a system may run a script instead of showing it.

**Playing** in the window lets time pass by itself (`play.set_real_time`), with sound. A click on the picture gives the mouse and the keys to the game, until Shift+Escape or a click elsewhere. The window, the game and screenshots share one renderer, so that assets are in the memory of the GPU once.

**Play mode** runs a *copy* of the scene. Stopping discards the copy and returns to the edited scene exactly. Commands state whether they apply to the edited scene or the running one.

## 4. Agent tools

The goal: "build me Tetris" works without human help. An agent has to be able to create content, run the game, act as a player, see the result, and find out what went wrong.

| Group | Tools |
|---|---|
| Learn | `engine.describe` (a guide, all components, their fields), `docs.read`, `docs.search` (including the Lua API) |
| Project | `project.create`, `project.open`, `project.get_settings`, `project.set_settings`, `project.validate` |
| Scenes | `scene.state`, `scene.create`, `scene.open`, `scene.save`, `scene.restore`, `scene.delete_copy`, `scene.tree`, `scene.query` |
| Entities | `entity.create`, `entity.get`, `entity.update`, `entity.duplicate`, `entity.delete`, `entity.reparent` |
| Components | `component.add`, `component.set`, `component.remove` |
| Prefabs | `prefab.create`, `prefab.instantiate`, `prefab.apply_overrides`, `prefab.revert_overrides`, `prefab.unpack` |
| Assets | `asset.list`, `asset.import`, `asset.get`, `asset.set_import_settings`, `asset.move`, `asset.delete`, `asset.restore`, `material.create`, `material.set`, `mesh.create`, `mesh.set`, `sound.create`, `sound.set`, `environment.fetch_polyhaven` |
| Scripts | `script.write`, `script.read`, `script.check` |
| Play | `play.start`, `play.stop`, `play.set_real_time`, `play.step`, `play.state`, `play.query`, `play.entity`, `play.eval` |
| Input | `input.press`, `input.release`, `input.set_axis`, `input.move_mouse`, `input.sequence` |
| Observe | `view.screenshot`, `log.read`, `profile.read` |
| Editing | `edit.undo`, `edit.redo`, `edit.history`, `edit.batch` |
| Test | `test.run` |
| Ship | `export.platforms`, `export.run`, `export.smoke_test` |

- `play.step(frames)` advances exactly that many fixed steps and returns new errors and log lines. Combined with `input.sequence`, results are repeatable.
- `play.query` and `play.entity` return entities, their components and the values in their scripts as JSON. Checking state is more dependable than judging a screenshot.
- `input.sequence` runs the game for the frames of each step, so that a whole series of taps is one call.
- A command that runs the game stops after 45 seconds and says how many frames there were, since clients often give up after a minute.
- `play.eval` runs a Lua expression in the running game, under the same sandbox. Pictures taken afterwards show what it changed.
- Commands take an asset as `{"path": "..."}` and look up its ID, which files need.
- `view.screenshot` returns a PNG of the game or the edited scene, from its own camera or any other place, and tells which entities are where in the picture.
- `script.write` refuses text that is not valid Lua, and a running game uses the new version at once.
- `test.run` runs the Lua files of the project whose names end with `_test.lua`. Agents can leave regression tests behind with the games they build. Each test has its own game, separate from that of `play.start`, and is a coroutine: `t:step(60)` hands over to the engine, which runs the game and then continues the test. So the game runs exactly as it always does. An error in the log fails the test, too.
- Large results are paged and say when they have been cut short.

### Example: Tetris

```
engine.describe → project.create → material.create ×7
→ prefab.create "block" → script.write "board.lua" → script.check
→ edit.batch [camera, light, environment, board entity, score text]
→ play.start
→ input.sequence [left, left, rotate, drop] → play.step 120
→ play.entity       board has 4 settled cells, score is 0
→ view.screenshot   looks right
→ script.write "tests/line_clear_test.lua" → test.run
→ export.run
```

This sequence is an acceptance test (07, M7): an agent given only the tools and `engine.describe` must finish it unaided.

## 5. Connecting

| Mode | Command | Use |
|---|---|---|
| Window | `moengine-editor` | People |
| Headless | `moengine-editor --headless --mcp` | Agent starts the editor itself; MCP over stdin and stdout |
| Attached | `moengine-editor --mcp-attach` | Small bridge joining an agent to an editor window that is already open, so a person can watch and work alongside |
| One-off | `moengine-editor run <command> --json '{…}'` | Scripts and CI |

- MCP is JSON-RPC 2.0, so the same dispatcher serves all three. The server speaks revision 2026-07-28, in which every request stands for itself, and 2025-11-25 and 2025-06-18, which begin with a handshake. Clients of both kinds are in use.
- A tool is a command: the same name, and schemas for its parameters and result. Mistakes in arguments are returned as results, so that the agent sees and can correct them.
- Requests are handled one after the other, so a request cannot be cancelled once it runs. A message can have at most 64 MB.
- `Editor` holds everything that belongs together: the commands, the open project, its scene and its game. All tools are always listed, but without a project only those work that describe the engine, read the log, or create and open projects.
- In headless MCP mode, stdout carries only protocol messages. Logs go to stderr, and so does anything that a library prints.
- The attached mode uses a Unix domain socket, which Windows has, too. It is in a directory that only the current user can open: `/tmp/moengine-<user ID>`, or `AppData\Local\moengine` on Windows. No network port is opened. Linux and macOS also tell which user connects, and others are refused.
- Each message on this socket gets one line as the answer, which is empty if none is due. So the bridge can wait for each answer and needs no threads. The window answers once per frame, between drawing and the commands of the person.
- The first window gets the agents. Another one takes over when that is closed, or uses another name with `--endpoint`, which `--mcp-attach` takes as well.
- When a person and an agent edit together, commands are applied in order of arrival. `entity.update` and `component.set` accept an `expected_revision`, and fail if someone else changed the entity first. The history shows who made each edit.
- In the headless mode, `PlayMode` creates a renderer when the first picture is asked for, so everything but pictures works without a GPU.

## 6. Limits on agents

- File tools are confined to the open project and the export folder. `asset.import` may read an outside file only by explicit path, which `--no-outside-files` forbids, as well as opening other projects. A `.gltf` file brings only buffers and images from its own directory.
- There is no tool for running shell commands.
- The only network tool is `environment.fetch_polyhaven`. It connects only to Poly Haven, and `--no-network` turns it off.
- Deleted assets go to `.moengine/trash`, and `asset.restore` brings them back.
- A command that changes files of assets imports them at once. If that breaks an asset that worked before, it puts the files back and returns the errors.
- Text in project files, asset names and logs is returned as data in clearly marked fields. It is not presented as instructions.
