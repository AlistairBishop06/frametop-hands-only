#!/usr/bin/env python3
"""Prepare FrameHands' user-only SteamVR drop-in without replacing other preloads."""
from pathlib import Path
import re
import shlex
import subprocess
import sys


MARKER = "# Managed by FrameHands camera hook"


def dropin(app, environment):
    library = str(app / "hands/build/libframehands-camera.so")
    if re.search(r"[\s:%\"\\]", library):
        raise ValueError("the FrameHands camera library path contains a character unsupported by LD_PRELOAD")
    assignments = dict(item.split("=", 1) for item in shlex.split(environment) if "=" in item)
    inherited = re.split(r"[:\s]+", assignments.get("LD_PRELOAD", ""))
    libraries = dict.fromkeys((library, *(item for item in inherited if item)))
    value = " ".join(libraries).replace("\\", "\\\\").replace('"', '\\"').replace("%", "%%")
    return f'{MARKER}\n[Service]\nEnvironment="LD_PRELOAD={value}"\n'


if __name__ == "__main__":
    environment = subprocess.check_output(
        ("systemctl", "--user", "show", "--property=Environment", "--value", "steamvr.service"), text=True
    )
    print(dropin(Path(sys.argv[1]), environment), end="")
