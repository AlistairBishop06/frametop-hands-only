#!/usr/bin/env python3
"""Check and install published FrameHands releases without modifying SteamOS."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import tempfile
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

APP = Path(__file__).resolve().parents[1]
STATUS = Path(os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{getattr(os, 'getuid', lambda: 0)()}") / "framehands/update-status"
REPO_API = "https://api.github.com/repos/AlistairBishop06/frametop-hands-only"
API = REPO_API + "/releases"
CONFIG = Path.home() / ".config/framehands/config"
TAG = re.compile(r"v(\d+)\.(\d+)\.(\d+)(?:-dev\.(\d+))?$")


def report(value):
    STATUS.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(mode="w", dir=STATUS.parent, delete=False) as stream:
        temp = Path(stream.name)
        try:
            stream.write(value + "\n")
            stream.close()
            temp.replace(STATUS)
        finally:
            temp.unlink(missing_ok=True)


def fetch(url):
    req = Request(url, headers={"User-Agent": "FrameHands-updater", "Accept": "application/vnd.github+json"})
    with urlopen(req, timeout=30) as response:
        return response.read()


def channel():
    if CONFIG.exists():
        for line in reversed(CONFIG.read_text().splitlines()):
            if line.startswith("UPDATE_CHANNEL="):
                return "dev" if line.partition("=")[2].strip() == "dev" else "stable"
    return "stable"


def version(tag):
    match = TAG.fullmatch(tag)
    if not match:
        return None
    major, minor, patch, dev = match.groups()
    return (int(major), int(minor), int(patch), 1 if dev is None else 0,
            int(dev) if dev is not None else 0)


def on_channel(tag, selected_channel):
    return version(tag) is not None and (selected_channel == "dev" or "-dev." not in tag)


def published(release, selected_channel):
    tag = release.get("tag_name", "")
    return (on_channel(tag, selected_channel) and not release.get("draft")
            and release.get("prerelease") == ("-dev." in tag))


def newer_published_release(listed, selected_channel):
    # GitHub can serve a new published release by tag before its release list
    # includes it. Git tags are only hints: confirm the public release record.
    try:
        tags = json.loads(fetch(REPO_API + "/tags?per_page=100"))
    except (URLError, ValueError):
        if listed is not None:
            return listed
        raise
    listed_version = version(listed["tag_name"]) if listed else ()
    newer_tags = {entry["name"] for entry in tags if on_channel(entry["name"], selected_channel)
                  and version(entry["name"]) > listed_version}
    # Limit requests when there are several newly pushed, unpublished tags.
    for tag in sorted(newer_tags, key=version, reverse=True)[:4]:
        try:
            release = json.loads(fetch(f"{API}/tags/{tag}"))
        except HTTPError as exc:
            if exc.code == 404:
                continue
            raise
        if release.get("tag_name") == tag and published(release, selected_channel):
            return release
    return listed


def latest(selected_channel):
    releases = json.loads(fetch(API + "?per_page=100"))
    listed = max((release for release in releases if published(release, selected_channel)),
                 key=lambda item: version(item["tag_name"]), default=None)
    release = newer_published_release(listed, selected_channel)
    if release is None:
        raise ValueError("no release found for this channel")
    tag = release["tag_name"]
    assets = {a["name"]: a["browser_download_url"] for a in release["assets"]}
    for name in ("framehands-aarch64.tar.gz", "SHA256SUMS"):
        expected = f"https://github.com/AlistairBishop06/frametop-hands-only/releases/download/{tag}/{name}"
        if assets.get(name) != expected:
            raise ValueError(f"missing or unexpected {name} URL")
    return tag, assets


def newer(tag, selected_channel, *, allow_rollback=True):
    installed = (APP / ".framehands-release-tag")
    current = installed.read_text().strip() if installed.exists() else ""
    # Switching back to Stable intentionally offers the latest stable build.
    if allow_rollback and selected_channel == "stable" and "-dev." in current:
        return True
    return version(current) is None or version(tag) > version(current)


def install(tag, assets):
    report("DOWNLOADING")
    with tempfile.TemporaryDirectory(prefix="framehands-update-") as temp:
        root = Path(temp)
        archive = fetch(assets["framehands-aarch64.tar.gz"])
        sums = fetch(assets["SHA256SUMS"]).decode("ascii")
        match = re.search(r"^([0-9a-f]{64})  framehands-aarch64\.tar\.gz$", sums, re.MULTILINE)
        if not match or hashlib.sha256(archive).hexdigest() != match.group(1):
            raise ValueError("release checksum failed")
        path = root / "framehands-aarch64.tar.gz"
        path.write_bytes(archive)
        with tarfile.open(path, "r:gz") as tar:
            for member in tar.getmembers():
                parts = Path(member.name).parts
                if member.name.startswith("/") or ".." in parts or not (member.isfile() or member.isdir()):
                    raise ValueError("unsafe release archive")
            tar.extractall(root / "release")
        installer = root / "release/install.sh"
        if not installer.is_file():
            raise ValueError("release installer missing")
        if not (root / "release/scripts/camera-hook.py").is_file():
            raise ValueError("This older release requires sudo. Choose a newer release.")
        report("INSTALLING")
        result = subprocess.run(["bash", str(installer)], cwd=root / "release", stdin=subprocess.DEVNULL)
        if result.returncode:
            raise RuntimeError(f"installer exited {result.returncode}")
    report("RESTART HEADSET")
    return 0


def main():
    automatic = len(sys.argv) == 3 and sys.argv[1] == "notify" and sys.argv[2] in ("stable", "dev")
    try:
        selected_channel = sys.argv[2] if automatic else channel()
        tag, assets = latest(selected_channel)
        if automatic:
            print("AVAILABLE " + tag if newer(tag, selected_channel, allow_rollback=False) else "UP TO DATE")
            return 0
        if not newer(tag, selected_channel):
            report("UP TO DATE")
            return 0
        if len(sys.argv) == 2 and sys.argv[1] == "check":
            report("AVAILABLE " + tag)
            return 0
        if len(sys.argv) == 3 and sys.argv[1] == "install" and sys.argv[2] == tag:
            return install(tag, assets)
        raise ValueError("usage: framehands-updater.py check|notify <stable|dev>|install <version>")
    except Exception as exc:
        error = "ERROR " + str(exc)[:80]
        if automatic:
            print(error, file=sys.stderr)
        else:
            report(error)
        return 1


if __name__ == "__main__":
    sys.exit(main())
