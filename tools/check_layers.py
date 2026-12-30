#!/usr/bin/env python3
"""Checks that modules include headers only from the layers below them, and
that only the script module uses Lua.

See docs/design/01-architecture.md, section 1.
"""

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent

# Lowest first. Modules on the same line must not depend on each other.
LAYERS = [
    ["core"],
    ["platform"],
    ["reflect"],
    ["scene"],
    ["assets"],
    ["renderer", "physics", "audio", "ui"],
    ["script"],
    ["runtime"],
    ["editor"],
    ["editor_ui"],
]
LEVEL = {module: i for i, layer in enumerate(LAYERS) for module in layer}
# Errors of Lua skip the destructors of C++ objects. Only these files, which
# follow the rules in lua_stack.h, may touch it.
LUA_FILES = {
    f"engine/script/src/{name}"
    for name in ("lua_stack.cc", "lua_stack.h", "sandbox.cc", "script_vm.cc")
}
LUA_INCLUDE = re.compile(
    r'^\s*#\s*include\s*[<"](?:\S*/)?(?:lua|lauxlib|lualib|lua_stack)\.h', re.M
)
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]moengine/([a-z0-9_]+)/', re.M)


def find_violations(module: str, text: str) -> list[str]:
    """Returns the modules that `text`, a file of `module`, may not include."""
    return [
        target
        for target in INCLUDE.findall(text)
        if target != module
        and (target not in LEVEL or LEVEL[target] >= LEVEL[module])
    ]


def uses_lua_wrongly(path: str, text: str) -> bool:
    """Whether the file at `path`, from the root, may not use Lua but does."""
    return path not in LUA_FILES and bool(LUA_INCLUDE.search(text))


def module_directories() -> dict[str, pathlib.Path]:
    engine = ROOT / "engine"
    result = {p.name: p for p in engine.iterdir() if p.is_dir()}
    for name in ("editor", "editor_ui"):
        if (ROOT / name).is_dir():
            result[name] = ROOT / name
    return result


def main() -> int:
    errors = []
    for module, directory in sorted(module_directories().items()):
        if module not in LEVEL:
            errors.append(f"{directory}: add module '{module}' to LAYERS")
            continue
        for path in sorted(directory.rglob("*")):
            if path.suffix not in (".h", ".cc"):
                continue
            name = path.relative_to(ROOT).as_posix()
            text = path.read_text(encoding="utf-8")
            for target in find_violations(module, text):
                errors.append(
                    f"{name}: '{module}' must not include '{target}'"
                )
            if uses_lua_wrongly(name, text):
                errors.append(f"{name}: use FunctionRegistry instead of Lua")
    print("\n".join(errors) if errors else "Layers: OK")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
