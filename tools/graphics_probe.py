#!/usr/bin/env python3
"""Runs the full go/no-go test for NVRHI on this machine.

See docs/design/07-implementation-plan.md, M1. Run it after changing the
version of NVRHI, MoltenVK or Slang. It opens a window, which briefly goes full
screen, and measures GPU time, so leave the machine alone meanwhile.

Usage: graphics_probe.py [--seconds N]    N: time spent resizing, default 600
"""

import argparse
import os
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=600)
    args = parser.parse_args()

    # Release, because it measures time.
    for command in (
        ["cmake", "--preset", "release"],
        [
            "cmake",
            "--build",
            "--preset",
            "release",
            "--target",
            "moengine_graphics_probe",
        ],
    ):
        if subprocess.run(command, cwd=ROOT, check=False).returncode != 0:
            return 1
    suffix = ".exe" if sys.platform == "win32" else ""
    probe = (
        ROOT
        / "build/release/engine/renderer"
        / f"moengine_graphics_probe{suffix}"
    )
    environment = {
        **os.environ,
        "MOENGINE_REQUIRE_GPU": "1",
        "MOENGINE_PROBE_SECONDS": str(args.seconds),
    }
    return subprocess.run([str(probe)], env=environment, check=False).returncode


if __name__ == "__main__":
    sys.exit(main())
