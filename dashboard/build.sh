#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build/include
. ../scripts/openvr.sh
read -r -a openvr_libs <<< "$OPENVR_LIBS"
read -r -a gbm_flags <<< "$(pkg-config --cflags --libs gbm libdrm)"
${CXX:-g++} -std=c++17 -O2 -Wall -o build/game_scene_test game_scene_test.cpp
build/game_scene_test
${CXX:-g++} -std=c++17 -O2 -Wall -Ibuild/include -o build/framehands-dashboard \
    framehands-dashboard.cpp ../renderer/panel_texture.cpp ../renderer/rendernode.cpp "${openvr_libs[@]}" "${gbm_flags[@]}"
strip --strip-unneeded build/framehands-dashboard
