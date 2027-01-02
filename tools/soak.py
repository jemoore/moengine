#!/usr/bin/env python3
"""Uses the editor and an exported game for a long time, and watches memory.

An agent edits, plays, tests and takes pictures in the editor, in rounds that
are all the same. At the same time, a game runs in a window, or with
--no-window, as fast as it can without one. Nobody plays it, so its window only
shows the start of the game, and must stay open. Memory has to stay the same
once everything was used for the first time, and nothing may fail.

Usage: soak.py [--minutes N] [--preset NAME] [--no-window]

See docs/release.md. It needs a GPU, and a display unless --no-window is given.
"""

import argparse
import itertools
import json
import pathlib
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
SUFFIX = ".exe" if sys.platform == "win32" else ""


def memory_mb(pid: int) -> float:
    """What a process uses, also if the system has compressed or moved it.

    Otherwise, memory that leaks and is never used again would not count.
    """
    if sys.platform == "win32":
        command = f"(Get-Process -Id {pid}).PrivateMemorySize64"
        output = subprocess.check_output(
            ["powershell", "-NoProfile", "-Command", command], text=True
        )
        return int(output) / 2**20
    if sys.platform == "darwin":
        output = subprocess.check_output(
            ["footprint", "-p", str(pid)],
            text=True,
            stderr=subprocess.DEVNULL,
        )
        return footprint_mb(output)
    status = pathlib.Path(f"/proc/{pid}/status").read_text(encoding="utf-8")
    return status_mb(status)


def footprint_mb(output: str) -> float:
    """Reads what footprint prints on a Mac."""
    match = re.search(r"Footprint: ([\d.]+) (KB|MB|GB)", output)
    if not match:
        raise ValueError("footprint has printed something else")
    return float(match[1]) * {"KB": 1 / 1024, "MB": 1, "GB": 1024}[match[2]]


def status_mb(status: str) -> float:
    """Reads /proc/<pid>/status on Linux. A process that has ended has none."""
    sizes = dict(re.findall(r"(VmRSS|VmSwap):\s+(\d+) kB", status))
    return (int(sizes["VmRSS"]) + int(sizes["VmSwap"])) / 1024


def growth_problem(samples: list[float]) -> str | None:
    """Compares the last third of the time with the one before it.

    The first third is for what is used for the first time.
    """
    third = len(samples) // 3
    if third < 5:
        return "there are too few samples; run longer"
    before = statistics.mean(samples[third : 2 * third])
    after = statistics.mean(samples[2 * third :])
    allowed = max(8.0, 0.03 * before)
    if after - before > allowed:
        return f"memory grew from {before:.1f} to {after:.1f} MB"
    return None


class Watch:
    """Samples the memory of a process until it is stopped."""

    def __init__(self, name: str, pid: int, seconds: float):
        self.name = name
        self.samples: list[float] = []
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, args=(pid, seconds))
        self._thread.start()

    def _run(self, pid: int, seconds: float) -> None:
        while not self._stop.wait(seconds):
            try:
                self.samples.append(memory_mb(pid))
            except (subprocess.CalledProcessError, OSError, LookupError, ValueError):
                return  # It has ended, which others notice.

    def finish(self) -> bool:
        self._stop.set()
        self._thread.join()
        shown = self.samples[:: max(1, len(self.samples) // 12)]
        print(f"{self.name}: " + " ".join(f"{s:.0f}" for s in shown) + " MB")
        problem = growth_problem(self.samples)
        print(f"{self.name}: {problem or 'memory is stable'}", flush=True)
        return problem is None


class Agent:
    def __init__(self, editor: pathlib.Path, project: pathlib.Path):
        self.process = subprocess.Popen(
            [editor, "--headless", "--mcp", "--no-network"]
            + ["--project", project],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            encoding="utf-8",
        )
        self._ids = itertools.count(1)
        self._ask(
            "initialize",
            {
                "protocolVersion": "2025-06-18",
                "capabilities": {},
                "clientInfo": {"name": "soak", "version": "1"},
            },
        )

    def _ask(self, method: str, params: dict) -> dict:
        request = {"jsonrpc": "2.0", "id": next(self._ids)}
        request |= {"method": method, "params": params}
        self.process.stdin.write(json.dumps(request) + "\n")
        self.process.stdin.flush()
        line = self.process.stdout.readline()
        if not line:
            raise RuntimeError(f"the editor has ended: {self.process.wait()}")
        return json.loads(line)["result"]

    def call(self, tool: str, **arguments) -> dict:
        result = self._ask("tools/call", {"name": tool, "arguments": arguments})
        if result.get("isError"):
            raise RuntimeError(f"{tool} failed: {result['content']}")
        return result.get("structuredContent") or {}

    def leave(self) -> int:
        self.process.stdin.close()
        return self.process.wait(timeout=60)


def progress(minutes: float, rounds: int, watches: list[Watch]) -> str:
    """One line, so that a run does not look as if it hangs."""
    memory = ", ".join(
        f"{w.name} {w.samples[-1]:.0f} MB" for w in watches if w.samples
    )
    line = f"{minutes:.0f} minutes, {rounds} rounds"
    return f"{line}, {memory}" if memory else line


def work(agent: Agent, scenes: list[str], number: int) -> None:
    """One round. The project is the same afterwards."""
    scene = scenes[number % len(scenes)]
    agent.call("scene.open", path=scene, discard_changes=True)
    path = "soak/a.material.json"
    agent.call(
        "material.create",
        path=path,
        material={"base_color": [number % 10 / 10, 0, 0, 1]},
        overwrite=True,
    )
    mesh = "soak/a.mesh.json"
    agent.call("mesh.create", path=mesh, overwrite=True)
    renderer = {"mesh": {"path": mesh}, "materials": [{"path": path}]}
    create = [
        {
            "command": "entity.create",
            "params": {"components": {"MeshRenderer": renderer}},
        }
    ]
    agent.call("edit.batch", commands=create * 50)
    agent.call("view.screenshot", camera={}, width=640, height=360)
    for command in ("edit.undo", "edit.redo", "edit.undo"):
        agent.call(command)
    agent.call("scene.save")
    agent.call("play.start", scene=scene)
    for _ in range(5):
        agent.call("play.step", frames=120)
        agent.call("view.screenshot", width=640, height=360)
    agent.call("play.stop")
    agent.call("asset.delete", asset=path, force=True)
    agent.call("project.validate")
    if number % 20 == 0:
        result = agent.call("test.run")
        if result.get("failed"):
            raise RuntimeError(f"tests failed: {result}")


def start_game(
    editor: pathlib.Path, directory: pathlib.Path, log: pathlib.Path, window: bool
):
    """Exports a game and starts it. It does not end by itself."""
    out = directory / "export"
    subprocess.run(
        [editor, "export", "--project", ROOT / "examples/skyball"]
        + ["--out", out],
        check=True,
        stdout=subprocess.DEVNULL,
    )
    programs = {
        "darwin": "*/Skyball.app/Contents/MacOS/Skyball",
        "win32": "*/Skyball/Skyball.exe",
    }
    pattern = programs.get(sys.platform, "*/Skyball/Skyball")
    (program,) = out.glob(pattern)
    arguments = ["--frames", str(2**31 - 1), "--log", log]
    if not window:
        arguments.append("--headless")
    return subprocess.Popen([program, *arguments], stderr=subprocess.DEVNULL)


def errors_in(log: pathlib.Path) -> list[str]:
    if not log.exists():
        return ["the game has no log"]
    entries = map(json.loads, log.read_text(encoding="utf-8").splitlines())
    return [e["message"] for e in entries if e["level"] == "error"]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--minutes", type=float, default=60)
    parser.add_argument("--preset", default="release")
    parser.add_argument("--no-window", action="store_true")
    args = parser.parse_args()

    editor = (
        ROOT / f"build/{args.preset}/apps/editor/moengine-editor{SUFFIX}"
    )
    interval = max(0.5, args.minutes * 60 / 240)
    ok = True
    with tempfile.TemporaryDirectory() as temporary:
        directory = pathlib.Path(temporary)
        project = directory / "project"
        shutil.copytree(ROOT / "tests/projects/feature_showcase", project)
        scenes = sorted(
            p.relative_to(project).as_posix()
            for p in (project / "scenes").glob("*.scene.json")
        )
        log = directory / "game.log"
        game = start_game(editor, directory, log, not args.no_window)
        agent = Agent(editor, project)
        watches = [
            Watch("editor", agent.process.pid, interval),
            Watch("game", game.pid, interval),
        ]
        print(f"This takes {args.minutes:g} minutes. An editor without a window works.")
        if not args.no_window:
            print("The game in the window only runs. Do not close it.")
        sys.stdout.flush()
        rounds = 0
        start = time.monotonic()
        end = start + args.minutes * 60
        next_report = start + 60
        try:
            while time.monotonic() < end:
                work(agent, scenes, rounds)
                rounds += 1
                if time.monotonic() >= next_report:
                    minutes = (time.monotonic() - start) / 60
                    print(progress(minutes, rounds, watches), flush=True)
                    next_report += 60
                if game.poll() is not None:
                    raise RuntimeError(
                        f"the game was closed or has crashed: {game.returncode}"
                    )
        except (RuntimeError, OSError, ValueError) as error:
            print(f"Round {rounds}: {error}")
            ok = False
        print(f"{rounds} rounds")
        for watch in watches:
            ok = watch.finish() and ok
        if game.poll() is None:
            game.terminate()
            game.wait()
        for message in errors_in(log):
            print(f"game: {message}")
            ok = False
        if agent.process.poll() is None and agent.leave() != 0:
            print("the editor did not end well")
            ok = False
    print("OK" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
