#!/usr/bin/env python3
"""Runs exported games on a machine without development tools, as in CI.

Usage: run_exports.py <directory with archives> [--image NAME] [--setup COMMAND]

The directory has one for each game, from `moengine-editor export --out`.
Unpacks each archive for this platform and runs the game for some seconds. It
must end without an error. With --image, it runs in a new container with only
what that image has. With --setup, runs that command there first, which has to
install a Vulkan driver and xvfb, and then also runs the game with a window.
"""

import argparse
import pathlib
import shutil
import subprocess
import sys
import tarfile
import tempfile

FRAMES = "600"


def unpack(archive: pathlib.Path, to: pathlib.Path) -> None:
    if sys.platform == "darwin":
        # Keeps permissions, and is what Finder uses.
        subprocess.run(["ditto", "-x", "-k", archive, to], check=True)
    elif archive.suffix == ".gz":
        with tarfile.open(archive) as file:
            file.extractall(to, filter="data")
    else:
        shutil.unpack_archive(archive, to)


def program_in(directory: pathlib.Path) -> pathlib.Path:
    patterns = {"darwin": "*.app/Contents/MacOS/*", "win32": "*/*.exe"}
    if sys.platform in patterns:
        (program,) = directory.glob(patterns[sys.platform])
        return program
    (package,) = directory.glob("*/game.mopak")
    return package.parent / package.parent.name


def check_signature(directory: pathlib.Path) -> None:
    (app,) = directory.glob("*.app")
    subprocess.run(
        ["codesign", "--verify", "--deep", "--strict", app], check=True)


def in_container(directory: pathlib.Path, program: pathlib.Path,
                 options: argparse.Namespace) -> list[list[str]]:
    """Returns the commands that run the game there."""
    is_windows = sys.platform == "win32"
    root = "C:\\game" if is_windows else "/game"
    separator = "\\" if is_windows else "/"
    path = separator.join((root,) + program.relative_to(directory).parts)
    run = ["docker", "run", "--rm", "--volume", f"{directory}:{root}",
           options.image]
    headless = [path, "--headless", "--frames", FRAMES]
    commands = [run + headless]
    if options.setup:
        script = f'{options.setup} && xvfb-run -a "$0" --frames {FRAMES}'
        commands.append(run + ["sh", "-c", script, path])
    return commands


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("exports", type=pathlib.Path)
    parser.add_argument("--image", default="")
    parser.add_argument("--setup", default="")
    options = parser.parse_args()
    platform = {"darwin": "macos-arm64", "win32": "windows-x64"}.get(
        sys.platform, "linux-x64")
    archives = sorted(options.exports.glob(f"*/{platform}/*-{platform}.*"))
    if not archives:
        print(f"There are no games for {platform} in {options.exports}.")
        return 1
    failed = []
    for archive in archives:
        print(f"== {archive.name}", flush=True)
        with tempfile.TemporaryDirectory() as temporary:
            directory = pathlib.Path(temporary).resolve()
            unpack(archive, directory)
            program = program_in(directory)
            if sys.platform == "darwin":
                check_signature(directory)
            if options.image:
                commands = in_container(directory, program, options)
            else:
                commands = [[program, "--headless", "--frames", FRAMES],
                            [program, "--frames", FRAMES]]
            for command in commands:
                code = subprocess.run(command, timeout=900).returncode
                print(f"ended with {code}", flush=True)
                if code != 0:
                    failed.append(archive.name)
    if failed:
        print("Failed: " + ", ".join(failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
