#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build/include
cxx=${CXX:-g++}
"$cxx" -std=c++17 -O2 -Wall -o build/grab-pose-test tests/grab_pose_test.cpp
build/grab-pose-test
python3 touch-sound.py build/touch.wav
. ../scripts/openvr.sh
"$cxx" -std=c++17 -O2 -fPIC -shared -fvisibility=hidden -fno-math-errno \
  -static-libstdc++ -static-libgcc -Wall -Wno-unused-parameter -Ibuild/include \
  -o build/driver_fh_pointer.so driver/driver_fh_pointer.cpp -lpthread
read -r -a openvr_libs <<< "$OPENVR_LIBS"
read -r -a gbm_flags <<< "$(pkg-config --cflags --libs gbm libdrm)"
"$cxx" -std=c++17 -O2 -Wall -Ibuild/include -I../renderer \
  -o build/fh-input helper/fh-input.cpp helper/quick_menu.cpp helper/direct_touch.cpp helper/touch_feedback.cpp \
  helper/touch_audio.cpp ../renderer/handcut.cpp ../renderer/panel_texture.cpp ../renderer/rendernode.cpp \
  "${openvr_libs[@]}" "${gbm_flags[@]}" -lpthread -ldl
strip --strip-unneeded build/driver_fh_pointer.so build/fh-input
