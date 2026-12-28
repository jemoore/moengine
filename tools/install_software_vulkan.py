#!/usr/bin/env python3
"""Installs a Vulkan driver that runs on the CPU, for GPU tests on Windows CI.

GitHub's Windows runners have neither a Vulkan driver nor the Vulkan loader.
Linux gets the same driver from its package manager.

Usage: install_software_vulkan.py <directory>

In GitHub Actions, also registers the driver for the whole machine and sets up
later steps to find the loader. Elsewhere, it only extracts the files and prints
the variables to set. Only for testing: nothing here is part of moengine or of
exported games.
"""

import hashlib
import os
import pathlib
import subprocess
import sys
import urllib.request

# Mesa's lavapipe, and the loader from LunarG.
ARCHIVES = {
    "mesa.7z": (
        "https://github.com/pal1000/mesa-dist-win/releases/download/26.3.3/"
        "mesa3d-26.3.3-release-msvc.7z",
        "13e1eac06eae95235d9fc539479e76249aae620073db2a9f3724c25a4d92f48c",
    ),
    "loader.zip": (
        "https://sdk.lunarg.com/sdk/download/1.4.370.0/windows/"
        "VulkanRT-X64-1.4.370.0-Components.zip",
        "c6da9e9a9cd77302e93fa4d1c5e1bbe7587abad80108d5dbebebe0d9ee9dd82f",
    ),
}


def download(url: str, sha256: str, path: pathlib.Path) -> None:
    request = urllib.request.Request(url, headers={"User-Agent": "ci"})
    with urllib.request.urlopen(request, timeout=120) as response:
        content = response.read()
    actual = hashlib.sha256(content).hexdigest()
    if actual != sha256:
        sys.exit(f"{url}: expected SHA-256 {sha256}, got {actual}")
    path.write_bytes(content)


def append_line(variable: str, line: str) -> None:
    print(line)
    if variable in os.environ:
        with open(os.environ[variable], "a", encoding="utf-8") as file:
            file.write(line + "\n")


def register_driver(driver: pathlib.Path) -> None:
    """Adds the driver to the registry.

    The loader ignores VK_DRIVER_FILES in elevated processes, which all are on
    GitHub's runners.
    """
    import winreg  # Exists only on Windows.

    with winreg.CreateKeyEx(
        winreg.HKEY_LOCAL_MACHINE,
        r"SOFTWARE\Khronos\Vulkan\Drivers",
        access=winreg.KEY_SET_VALUE | winreg.KEY_WOW64_64KEY,
    ) as key:
        winreg.SetValueEx(key, str(driver), 0, winreg.REG_DWORD, 0)


def main() -> int:
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    directory = pathlib.Path(sys.argv[1]).resolve()
    directory.mkdir(parents=True, exist_ok=True)
    for name, (url, sha256) in ARCHIVES.items():
        download(url, sha256, directory / name)
        subprocess.run(
            ["7z", "x", "-y", f"-o{directory}", str(directory / name)],
            check=True,
            stdout=subprocess.DEVNULL,
        )
    driver = directory / "x64" / "lvp_icd.x86_64.json"
    loader = next(directory.glob("VulkanRT*/x64/vulkan-1.dll")).parent
    if not driver.exists():
        sys.exit(f"{driver} is missing from the archive")
    if os.environ.get("GITHUB_ACTIONS") == "true":
        register_driver(driver)
    else:
        print(f"VK_DRIVER_FILES={driver}")
    append_line("GITHUB_PATH", str(loader))
    return 0


if __name__ == "__main__":
    sys.exit(main())
