#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work="$root/build"
python3 "$root/mercury/fetch-models.py" "$work/mercury-test-models"
cmake --build "$work/mercury-deps/engine" --target mercury-smoke
LD_LIBRARY_PATH="$work/mercury" \
    "$work/mercury-deps/engine/mercury-smoke" "$work/mercury-test-models" "$@"
