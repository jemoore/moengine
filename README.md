# moengine

A 3D game engine for Windows, Linux and macOS (Apple Silicon), written in C++20.

People and AI agents build games with graphics, physics, sound and Lua scripts in
the editor, and export them for all three systems.

- [How to build a game](docs/reference/guide.md), for agents and people
- [Everything scripts can use](docs/reference/lua.md)
- [What stays the same in later versions](docs/reference/compatibility.md)
- [What is new](CHANGELOG.md)
- [Design](docs/design/README.md)

## Use it with an agent

`moengine-editor` is a server for the Model Context Protocol. Agents start it with
this command, in a directory with a `project.json`:

```sh
build/release/apps/editor/moengine-editor --headless --mcp --project <directory>
```

To work together with an agent, open the editor's window yourself, and let the
agent start this instead:

```sh
build/release/apps/editor/moengine-editor --mcp-attach
```

[`examples/`](examples/README.md) has two games that were built this way.

## Export a game

Choose "Export game" in the editor's File menu, let an agent do it, or run this:

```sh
build/release/apps/editor/moengine-editor export --project <directory>
```

## Build and test

Needs CMake 3.25+, Ninja and a C++20 compiler (MSVC 2022, Clang 17+, GCC 13+, or
Xcode 16+). On Windows, use a Visual Studio developer prompt. On Linux, also
install `xorg-dev libwayland-dev libxkbcommon-dev`.

```sh
cmake --workflow --preset release
```

Contributor and agent guidelines are in [AGENTS.md](AGENTS.md).

## License

Licensed under either of

- Apache License, Version 2.0 ([LICENSE-APACHE](LICENSE-APACHE) or <http://www.apache.org/licenses/LICENSE-2.0>)
- MIT license ([LICENSE-MIT](LICENSE-MIT) or <http://opensource.org/licenses/MIT>)

at your option.

Third-party software keeps its own licenses, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Unless you explicitly state otherwise, any contribution intentionally submitted
for inclusion in the work by you, as defined in the Apache-2.0 license, shall be
dual licensed as above, without any additional terms or conditions.
