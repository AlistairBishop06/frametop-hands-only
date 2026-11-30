"""Fetch the pinned Mercury weights directly from Monado's Git LFS server."""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile
from urllib.error import URLError
from urllib.request import Request, urlopen


# LFS object IDs and sizes from monado/utilities/hand-tracking-models at
# 37a8a81bc8f433ac6cbdf2471909d2bac74beca1. They pin the model contents.
BATCH = "https://gitlab.freedesktop.org/monado/utilities/hand-tracking-models.git/info/lfs/objects/batch"
MODELS = {
    "grayscale_detection_160x160.onnx": (
        "1f1a039a266e13dc186bb884430ebd9c8216bdda680ab08a533d4c671f27ed36", 7299956),
    "grayscale_keypoint_jan18.onnx": (
        "40c0daa598cedb993b54fff17685231b7465d6db342656c401b01c2029efd1d5", 3966382),
}


def valid(path, oid, size):
    if not path.is_file() or path.stat().st_size != size:
        return False
    return hashlib.sha256(path.read_bytes()).hexdigest() == oid


def fetch(folder, check_only):
    missing = {name: (oid, size) for name, (oid, size) in MODELS.items()
               if not valid(folder / name, oid, size)}
    if check_only or not missing:
        return not missing

    folder.mkdir(parents=True, exist_ok=True)
    lfs_json = "application/vnd.git-lfs+json"
    request = Request(BATCH, headers={"Accept": lfs_json, "Content-Type": lfs_json},
                      data=json.dumps({
                          "operation": "download",
                          "transfers": ["basic"],
                          "objects": [{"oid": oid, "size": size} for oid, size in missing.values()],
                      }).encode())
    with urlopen(request, timeout=15) as reply:
        objects = {obj["oid"]: obj for obj in json.load(reply)["objects"]}

    for name, (oid, size) in missing.items():
        action = objects[oid]["actions"]["download"]
        target = folder / name
        with tempfile.TemporaryDirectory(dir=folder) as temp:
            download = Path(temp) / name
            request = Request(action["href"], headers=action.get("header", {}))
            with urlopen(request, timeout=15) as reply, download.open("wb") as stream:
                remaining = size + 1  # Reject oversized payloads as well as truncated ones.
                while remaining:
                    chunk = reply.read(min(remaining, 256 * 1024))
                    if not chunk:
                        break
                    stream.write(chunk)
                    remaining -= len(chunk)
            if not valid(download, oid, size):
                raise ValueError(f"size or SHA-256 mismatch for {name}")
            download.replace(target)
    return True


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", nargs="?", type=Path,
                        default=Path.home() / ".cache/framehands/models/mercury")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    try:
        raise SystemExit(0 if fetch(args.directory, args.check) else 1)
    except (OSError, URLError, ValueError, KeyError) as error:
        parser.exit(1, f"Could not verify or fetch the Mercury weights: {error}\n")
