# Examples

Complete games, built only with the tools that the editor offers to AI agents.

| Game | What it shows |
|---|---|
| `tetris/` | Rules in a module of their own, input with repetition, text, saved scores |
| `skyball/` | Physics, prefabs, moving platforms, a camera that follows, several levels |

```sh
build/debug/apps/editor/moengine-editor --project examples/tetris
build/debug/apps/editor/moengine-editor run test.run --project examples/tetris
build/debug/apps/editor/moengine-editor export --project examples/tetris --out build/export
```

Their tests run with those of the engine. Those of Skyball play each level to its
end. The sky of Skyball is from Poly Haven (CC0), see the file next to it.
