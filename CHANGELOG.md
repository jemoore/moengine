# Changes

What users of the engine notice. Versions follow
[compatibility.md](docs/reference/compatibility.md).

## 1.0.0

The first release.

- **Editor** for Windows, Linux and macOS (Apple Silicon), with gizmos, undo,
  play mode, and recovery of changes that were not saved.
- **Agents** can do everything that people can, over the Model Context Protocol,
  with or without a window.
- **Graphics:** physically based materials, lighting from HDR images, soft
  shadows, ambient occlusion, and glTF import.
- **Gameplay:** sandboxed Lua scripts, prefabs, rigid bodies, characters, sound,
  input from keyboard, mouse and gamepad, text and images in front of the scene,
  and saved data.
- **Export** of games that run without the editor, for all three systems. For
  another system than yours, this needs its template, which CI builds.

Known limits:

- No animation of skeletons. It is planned for 1.1.
- Rigid bodies and characters cannot be children of other entities.
- Importing many textures of 4096 x 4096 pixels at once needs several gigabytes
  of memory.
- Systems warn players of downloaded games that are not signed. Signing needs
  your own certificate. It has not been tried with a real one yet.
