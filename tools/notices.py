#!/usr/bin/env python3
"""Checks dependency licenses and maintains THIRD_PARTY_NOTICES.md.

Usage: notices.py [--write] <build directory>

The build directory must be configured, because license texts are read from the
downloaded sources. Libraries used on one platform only are not downloaded
elsewhere, so cmake/licenses/<name>.txt holds a copy of their license. Without
--write, fails if the file is out of date.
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
    "FTL",
    "MIT",
    "Unlicense",
    "Zlib",
}


def find_problems(manifest: dict) -> list[str]:
    problems = []
    for name, entry in manifest.items():
        # An LLVM exception only grants further rights.
        if entry["license"].removesuffix(" WITH LLVM-exception") not in ALLOWED:
            problems.append(f"{name}: license {entry['license']} not allowed")
        if "archives" in entry:
            pinned = all(
                len(archive["sha256"]) == 64
                for archive in entry["archives"].values()
            )
        else:
            pinned = len(entry["commit"]) == 40 and len(entry["sha256"]) == 64
        if not pinned:
            problems.append(f"{name}: needs a full commit hash and SHA-256")
    return problems


def read_license(name: str, entry: dict, build: pathlib.Path) -> str:
    source = build / "_deps" / f"{name}-src" / entry["license_file"]
    copy = ROOT / "cmake" / "licenses" / f"{name}.txt"
    if not copy.exists():
        text = source.read_text(encoding="utf-8")
        # Some libraries have their license only in a part of a source file.
        if "license_lines" in entry:
            first = entry.get("license_first_line", 1) - 1
            lines = text.splitlines()[first : first + entry["license_lines"]]
            text = "\n".join(lines) + "\n"
        return text
    text = copy.read_text(encoding="utf-8")
    if source.exists() and source.read_text(encoding="utf-8") != text:
        sys.exit(f"{copy} differs from {source}; update the copy")
    return text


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
        # What a license wants to be said in addition to its text.
        credit = f"{entry['credit']}\n\n" if "credit" in entry else ""
        parts.append(
            f"\n## {name} {entry['version']}\n\n"
            f"<https://github.com/{entry['repository']}> "
            f"({entry['license']})\n\n{credit}```text\n{text}\n```\n"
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

    texts = {
        name: read_license(name, entry, args.build_directory)
        for name, entry in manifest.items()
        if entry["shipped"]
    }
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
