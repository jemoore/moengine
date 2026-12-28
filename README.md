# moengine

A 3D game engine for Windows, Linux and macOS (Apple Silicon), written in C++20.

Early development: the core library and the GPU device exist so far. See the
[design](docs/design/README.md) and the
[implementation plan](docs/design/07-implementation-plan.md).

## Build and test

Needs CMake 3.25+, Ninja and a C++20 compiler (MSVC 2022, Clang 17+, GCC 13+, or
Xcode 16+). On Windows, use a Visual Studio developer prompt. On Linux, also
install `xorg-dev libwayland-dev libxkbcommon-dev`.

```sh
cmake --workflow --preset debug
```

Contributor and agent guidelines are in [AGENTS.md](AGENTS.md). Licenses of
bundled software are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
