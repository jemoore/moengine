#!/usr/bin/env python3
"""Checks dependency licenses and maintains THIRD_PARTY_NOTICES.md.

Usage: notices.py [--write] <build directory>

The build directory must be configured, because license texts are read from the
downloaded sources. Without --write, fails if the file is out of date.
"""

import argparse
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "THIRD_PARTY_NOTICES.md"

# Licenses that permit closed-source commercial distribution.
ALLOWED = {
    "Apache-2.0",
    "BSD-2-Clause",
    "BSD-3-Clause",
    "MIT",
    "Unlicense",
    "Zlib",
}


def find_problems(manifest: dict) -> list[str]:
    problems = []
    for name, entry in manifest.items():
        if entry["license"] not in ALLOWED:
            problems.append(f"{name}: license {entry['license']} not allowed")
        if len(entry["commit"]) != 40 or len(entry["sha256"]) != 64:
            problems.append(f"{name}: needs a full commit hash and SHA-256")
    return problems


def render(manifest: dict, texts: dict[str, str]) -> str:
    parts = [
        "# Third-party notices\n\n"
        "moengine and games made with it contain the software below. Generated\n"
        "by `tools/notices.py`; do not edit.\n"
    ]
    for name, entry in sorted(manifest.items()):
        if not entry["shipped"]:
            continue
        lines = texts[name].replace("\r\n", "\n").strip().split("\n")
        text = "\n".join(line.rstrip() for line in lines)
        parts.append(
            f"\n## {name} {entry['version']}\n\n"
            f"<https://github.com/{entry['repository']}> "
            f"({entry['license']})\n\n```text\n{text}\n```\n"
        )
    return "".join(parts)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    parser.add_argument("build_directory", type=pathlib.Path)
    args = parser.parse_args()

    manifest = json.loads(
        (ROOT / "cmake" / "dependencies.json").read_text(encoding="utf-8")
    )
    problems = find_problems(manifest)
    if problems:
        print("\n".join(problems))
        return 1

    texts = {}
    for name, entry in manifest.items():
        source = args.build_directory / "_deps" / f"{name}-src"
        texts[name] = (source / entry["license_file"]).read_text(
            encoding="utf-8"
        )
    expected = render(manifest, texts)
    if args.write:
        OUTPUT.write_text(expected, encoding="utf-8", newline="\n")
        print(f"Wrote {OUTPUT.name}")
        return 0
    if not OUTPUT.exists() or OUTPUT.read_text(encoding="utf-8") != expected:
        print(f"{OUTPUT.name} is out of date; run tools/notices.py --write")
        return 1
    print("Notices: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
