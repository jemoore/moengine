# Compatibility

What stays the same in all versions 1.x, so that games and agents go on working.

## What is promised

- **Scripts.** Each function, property, constant and callback in
  [lua.md](lua.md) stays, with its parameters and what it returns.
- **Components and materials.** Fields keep their names, types and defaults.
- **Commands.** Each command of the editor keeps its name, its parameters and the
  fields of its result.
- **Files.** A newer version opens the projects, scenes, prefabs, materials and
  saved games of older ones. The reverse is not promised: a file that a newer
  version has saved may need that version.
- **Exported games** contain their own player, so nothing can change them.

A new version can add functions, components, commands, optional parameters, fields
and names of an option. Programs that read results must ignore fields that they
do not know.

## What is not promised

- The C++ interface. Programs that link the library may need changes.
- The cache in `.moengine/`, which can always be deleted, and the format of
  packages and logs.
- The exact picture, sound and movement. Physics gives the same result again with
  the same version on the same system, not with another one.
- The wording of messages.
- What was clearly a mistake. Such changes are listed in the notes of a release.

## How it is checked

`interface.txt` lists all of this, one thing per line. `CompatibilityTest` fails
if a line is no longer true, or if something that exists needs more than before.
To add what is new, run

```sh
MOENGINE_UPDATE_GOLDENS=1 ctest --preset debug -R Compatibility
```

This never removes a line. If a change to one is right, such as a wider range,
edit the file by hand and say why in the commit. If the meaning of a field has to
change, give the component a new version and a migration, which changes old data
when it is read.
