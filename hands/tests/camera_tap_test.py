"""Exercise the real camera adapter with a fake XRService and read-only ring consumer."""
import errno
import mmap
import os
from pathlib import Path
import struct
import subprocess
import sys
import time


def wait_until(fn, seconds=4):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if result := fn():
            return result
        time.sleep(0.015)
    raise AssertionError(f"timed out waiting for {fn.__name__}")


def frame(path):
    if not path.exists():
        return None
    with path.open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as ring:
        magic, version, _, count = struct.unpack_from("<8sIII", ring)
        assert (magic, version, count) == (b"FHRING01", 1, 1)
        node, fmt, width, height, stride, slots, offset, size, n = struct.unpack_from("<iIIIIIQQQ", ring, 64 + 64)
        assert (node, fmt, width, height, stride, slots) == (77, 0, 1056, 1024, 1056, 4)
        if not n:
            return None
        slot = offset + n % slots * size
        seq, frame_no, capture, dequeued, published = struct.unpack_from("<5Q", ring, slot)
        if seq != 2 * n + 2:
            return None
        pixels = ring[slot + 64:slot + 64 + width]
        if seq != struct.unpack_from("<Q", ring, slot)[0]:
            return None
        raw_offset = time.clock_gettime_ns(time.CLOCK_MONOTONIC_RAW) - time.monotonic_ns()
        assert frame_no == n and 0 < capture - raw_offset <= dequeued + 1_000_000 and dequeued <= published
        assert min(pixels) < max(pixels)
        return n


def main():
    root = Path(sys.argv[1])
    (root / "video77").touch()
    ring = root / "framehands/cam-ring"
    addr = root / "framehands/camera.sock"
    producer_env = os.environ | {"LD_PRELOAD": f"{root}/libtap.so:{root}/libfake.so"}
    restore_signals = True
    try:
        os.close(os.memfd_create("camera-test"))
    except OSError as error:
        if error.errno != errno.ENOSYS:
            raise
        # WSL 1 can pass descriptors but ignores MSG_NOSIGNAL on Unix sockets.
        restore_signals = False
    for memory in ("mmap", "dmabuf"):
        receiver = subprocess.Popen([root / "receiver", "--status", "0"])
        producer = None
        try:
            wait_until(addr.is_socket)
            assert not ring.exists()
            assert subprocess.run([root / "receiver"], check=False).returncode != 0
            producer = subprocess.Popen([root / "XRService", "4", memory], env=producer_env, restore_signals=restore_signals)
            marker = root / "framehands-camera.loaded"
            wait_until(lambda: marker.is_file() and marker.read_text().splitlines()[:1] == [str(producer.pid)])
            first = wait_until(lambda: frame(ring))
            wait_until(lambda: (frame(ring) or 0) > first)
            receiver.terminate()
            assert receiver.wait(timeout=2) == 0
            assert producer.poll() is None and not addr.exists() and not ring.exists()
            receiver = subprocess.Popen([root / "receiver", "--status", "0"])
            wait_until(lambda: frame(ring))
            assert producer.wait(timeout=10) == 0
        finally:
            if receiver.poll() is None:
                receiver.terminate()
                receiver.wait(timeout=2)
            if producer and producer.poll() is None:
                producer.terminate()
                producer.wait(timeout=2)
    print("User camera hook passed: MMAP, DMA-BUF swaps, shared ring, and receiver stop/restart")


if __name__ == "__main__":
    main()
