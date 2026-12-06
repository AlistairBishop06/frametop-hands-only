#!/usr/bin/env bash
# Native ARM64 build. Run on a Linux ARM64 machine with the dependencies in README.md.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
[ "$(uname -m)" = aarch64 ] || { echo 'FrameHands builds only on aarch64' >&2; exit 1; }
export CMAKE_BUILD_PARALLEL_LEVEL=${CMAKE_BUILD_PARALLEL_LEVEL:-$(nproc)}
"$root/hands/models.sh" fetch
make -C "$root/hands" -j "$CMAKE_BUILD_PARALLEL_LEVEL" check all
bash "$root/hands/mercury/build.sh"
bash "$root/hands/ume/build.sh"
if (( CMAKE_BUILD_PARALLEL_LEVEL < 3 )); then
    for component in renderer pointer dashboard; do bash "$root/$component/build.sh"; done
else
    children=()
    for component in renderer pointer dashboard; do
        bash "$root/$component/build.sh" &
        children+=("$!")
    done
    status=0
    for pid in "${children[@]}"; do wait "$pid" || status=1; done
    exit "$status"
fi
