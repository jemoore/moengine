#!/usr/bin/env python3
"""Runs every check required before a commit. The same script runs in CI.

  tools/check.py             all checks
  tools/check.py --fix       also reformat code and update the notices
  tools/check.py --no-tidy   skip clang-tidy, the slowest check

Setup, once:
  python3 -m venv .venv
  .venv/bin/pip install -r tools/requirements.txt   (Windows: .venv\\Scripts)
"""

import argparse
import concurrent.futures
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE_DIRECTORIES = ["engine", "editor", "editor_ui", "apps", "tests"]
PRESET = "debug"


def find_tool(name: str) -> str:
    """Prefers the pinned version in .venv over one on the PATH."""
    for candidate in (f".venv/bin/{name}", f".venv/Scripts/{name}.exe"):
        if (ROOT / candidate).exists():
            return str(ROOT / candidate)
    found = shutil.which(name)
    if not found:
        sys.exit(f"{name} not found. See the setup steps in tools/check.py.")
    return found


def run(title: str, command: list[str]) -> bool:
    print(f"\n== {title}", flush=True)
    return subprocess.run(command, cwd=ROOT, check=False).returncode == 0


def sources(*suffixes: str) -> list[str]:
    return sorted(
        str(path)
        for directory in SOURCE_DIRECTORIES
        for path in (ROOT / directory).rglob("*")
        if path.suffix in suffixes
    )


def run_tidy(build: pathlib.Path) -> bool:
    print("\n== clang-tidy", flush=True)
    command = [find_tool("clang-tidy"), "--quiet", "-p", str(build)]
    if sys.platform == "darwin":
        # A clang-tidy from outside Xcode does not know where the SDK is.
        sdk = subprocess.run(
            ["xcrun", "--show-sdk-path"],
            capture_output=True,
            text=True,
            check=True,
        ).stdout.strip()
        command += [f"--extra-arg=-isysroot{sdk}"]

    def check(path: str) -> subprocess.CompletedProcess:
        return subprocess.run(
            [*command, path],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )

    ok = True
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        for result in pool.map(check, sources(".cc")):
            if result.returncode != 0:
                ok = False
                print(result.stdout + result.stderr)
    print("clang-tidy: " + ("OK" if ok else "FAILED"))
    return ok


def main() -> int:
    parser = argparse.ArgumentParser(description="Runs pre-commit checks.")
    parser.add_argument("--fix", action="store_true")
    parser.add_argument("--no-tidy", action="store_true")
    args = parser.parse_args()

    build = ROOT / "build" / PRESET
    python = sys.executable
    format_mode = ["-i"] if args.fix else ["--dry-run", "--Werror"]
    results = {
        "format": run(
            "clang-format",
            [find_tool("clang-format"), *format_mode, *sources(".h", ".cc")],
        ),
        "layers": run("Layers", [python, "tools/check_layers.py"]),
        "tool tests": run("Tool tests", [python, "tools/tools_test.py"]),
        "build and test": run(
            "Build and test", ["cmake", "--workflow", "--preset", PRESET]
        ),
        "notices": run(
            "Notices",
            [
                python,
                "tools/notices.py",
                *(["--write"] if args.fix else []),
                str(build),
            ],
        ),
    }
    if not args.no_tidy:
        results["clang-tidy"] = run_tidy(build)

    failed = [name for name, ok in results.items() if not ok]
    print("\n" + ("FAILED: " + ", ".join(failed) if failed else "All OK"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
