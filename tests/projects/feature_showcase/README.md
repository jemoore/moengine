# Feature showcase

A game that uses everything the engine can do and checks that it works. It
starts with a menu of areas. Each one shows its results in the corner, and asks
for a key or a click where a player is needed.

```sh
build/debug/editor/moengine_play tests/projects/feature_showcase   # by hand
ctest --preset debug -R FeatureShowcase                            # as a test
```

The test plays it at several frame rates and does what the areas ask for. It
fails if a function, callback or component field is not used here.
`assets/tests/` has tests for the editor's command `test.run`.

After writing a scene, prefab or material by hand, run the test with
`MOENGINE_UPDATE_GOLDENS=1`. It stores the file as the editor would, and finds
the IDs of assets by their path.

## Origin of the files

- Models, textures and the sky were calculated for this project.
- The sounds are those of the tests in `engine/audio`.
- `RobotoCondensed-Bold.ttf` is from Roboto 2.138, under the Apache License 2.0
  in `assets/fonts/LICENSE`.
