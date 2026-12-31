#!/usr/bin/env python3
"""Joins an editor window as an agent does. Needs a display and a GPU.

Usage: test_attach.py EDITOR PROJECT
"""

import json
import pathlib
import shutil
import subprocess
import sys
import time

ENDPOINT = "attach-test"


class Agent:
    """Starts the bridge and talks to the editor through it."""

    def __init__(self, editor: str):
        self._bridge = subprocess.Popen(
            [editor, "--mcp-attach", "--endpoint", ENDPOINT],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
            encoding="utf-8",
        )
        self._last_id = 0

    def send(self, message: dict) -> None:
        self._bridge.stdin.write(json.dumps({"jsonrpc": "2.0", **message}) + "\n")
        self._bridge.stdin.flush()

    def ask(self, method: str, params: dict) -> dict:
        self._last_id += 1
        self.send({"id": self._last_id, "method": method, "params": params})
        line = self._bridge.stdout.readline()
        if not line:
            raise ConnectionError("the bridge has ended")
        answer = json.loads(line)
        assert answer["id"] == self._last_id, answer
        return answer["result"]

    def call(self, tool: str, arguments: dict) -> dict:
        result = self.ask("tools/call", {"name": tool, "arguments": arguments})
        assert not result.get("isError"), result
        return result

    def leave(self) -> int:
        self._bridge.stdin.close()
        return self._bridge.wait(timeout=30)


def join(editor: str) -> Agent:
    """Waits until the window is open."""
    handshake = {
        "protocolVersion": "2025-06-18",
        "capabilities": {},
        "clientInfo": {"name": "test", "version": "1"},
    }
    for _ in range(100):
        agent = Agent(editor)
        try:
            agent.ask("initialize", handshake)
            agent.send({"method": "notifications/initialized"})
            return agent
        except (ConnectionError, OSError):
            time.sleep(0.5)
    raise TimeoutError("the window did not open")


def main() -> None:
    path, project = sys.argv[1:]
    # With .exe on Windows.
    editor = shutil.which(pathlib.Path(path).resolve())
    if not editor:
        sys.exit(f"{path} does not exist")
    # Far more frames than needed, in case that the test hangs.
    window = subprocess.Popen(
        [editor, "--project", project, "--endpoint", ENDPOINT, "--frames", "100000"],
        stdin=subprocess.DEVNULL,
    )
    try:
        agent = join(editor)

        def count() -> int:
            state = agent.call("scene.state", {})
            return state["structuredContent"]["entity_count"]

        before = count()
        agent.call("entity.create", {"name": "from an agent"})
        assert count() == before + 1
        picture = agent.call("view.screenshot", {"width": 640, "height": 360})
        assert any(part["type"] == "image" for part in picture["content"])
        assert agent.leave() == 0
        # The window goes on, and another agent can join.
        agent = join(editor)
        assert count() == before + 1
        assert agent.leave() == 0
        assert window.poll() is None
    finally:
        window.kill()
        window.wait()
    print("An agent has joined the window.")


if __name__ == "__main__":
    main()
