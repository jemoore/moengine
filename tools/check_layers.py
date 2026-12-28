#!/usr/bin/env python3
"""Checks that modules include headers only from the layers below them.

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
]
LEVEL = {module: i for i, layer in enumerate(LAYERS) for module in layer}
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]moengine/([a-z0-9_]+)/', re.M)


def find_violations(module: str, text: str) -> list[str]:
    """Returns the modules that `text`, a file of `module`, may not include."""
    return [
        target
        for target in INCLUDE.findall(text)
        if target != module
        and (target not in LEVEL or LEVEL[target] >= LEVEL[module])
    ]


def module_directories() -> dict[str, pathlib.Path]:
    engine = ROOT / "engine"
    result = {p.name: p for p in engine.iterdir() if p.is_dir()}
    if (ROOT / "editor").is_dir():
        result["editor"] = ROOT / "editor"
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
            for target in find_violations(
                module, path.read_text(encoding="utf-8")
            ):
                errors.append(
                    f"{path.relative_to(ROOT)}: '{module}' must not include "
                    f"'{target}'"
                )
    print("\n".join(errors) if errors else "Layers: OK")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
