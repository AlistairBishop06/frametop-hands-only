#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=$here/../build
source "$here/../ume/source.sh"
ume_source "$out/ume-deps"
mkdir -p "$out"
src=$(mktemp -d "$out/camera.XXXXXX")
test_run=
trap 'rm -rf -- "$src"; if [[ -n $test_run ]]; then rm -rf -- "$test_run"; fi' EXIT
git -C "$ume_src" archive "$ume_rev" LICENSE src/camtap src/daemon/camtap_source.h src/daemon/camtap_source.cpp tests/camtap | tar -x -C "$src"
patch -d "$src" -p1 --fuzz=0 -s -f < "$here/camtap.patch"
cxx=${CXX:-g++}
flags=(-std=c++17 -O2 -Wall -Wextra -I"$src/src" -pthread)
"$cxx" "${flags[@]}" -fPIC -shared -fvisibility=hidden -static-libstdc++ -static-libgcc \
  "$src/src/camtap/camtap_shim.cpp" -Wl,--exclude-libs,ALL -ldl -o "$out/libframehands-camera.so"
"$cxx" "${flags[@]}" -static-libstdc++ -static-libgcc "$here/receiver.cpp" \
  "$src/src/daemon/camtap_source.cpp" -o "$out/fh-camera-receiver"
cp "$src/LICENSE" "$out/FrameHands-camera-UmeFrame-LICENSE"

if [[ ${1:-} == --check ]]; then
  # Keep the Unix socket path short on CI and use a fake device file under this private directory.
  test_run=$(mktemp -d /tmp/framehands-camera.XXXXXX)
  test_flags=("-DFH_CAMERA_TEST_DIRECTORY=\"$test_run\"" "-DFH_CAMERA_TEST_NODE=\"$test_run/video77\"")
  "$cxx" "${flags[@]}" "${test_flags[@]}" -fPIC -shared -fvisibility=hidden \
    "$src/src/camtap/camtap_shim.cpp" -ldl -o "$test_run/libtap.so"
  "$cxx" "${flags[@]}" "${test_flags[@]}" "$here/receiver.cpp" "$src/src/daemon/camtap_source.cpp" \
    -o "$test_run/receiver"
  for fake in fake_v4l2 fake_xrservice; do
    sed "s|/dev/video77|$test_run/video77|g" "$src/tests/camtap/$fake.cpp" > "$src/$fake.cpp"
  done
  "$cxx" "${test_flags[@]}" -include "$here/../tests/fake_memfd.h" -fPIC -shared "$src/fake_v4l2.cpp" -ldl -o "$test_run/libfake.so"
  "$cxx" "${test_flags[@]}" -include "$here/../tests/fake_memfd.h" "$src/fake_xrservice.cpp" -o "$test_run/XRService"
  python3 "$here/../tests/camera_tap_test.py" "$test_run"
fi
