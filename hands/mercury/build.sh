#!/usr/bin/env bash
# Build only the Mercury tracker from Monado. The full OpenXR runtime is never installed.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
work="$here/../build/mercury-deps"
out="$here/../build/mercury"
mkdir -p "$work" "$out"

fetch() {
    local name=$1 url=$2 sum=$3
    if ! (cd "$work" && echo "$sum  $name" | sha256sum -c --status); then
        curl -fsSL --retry 3 -o "$work/$name.new" "$url"
        (cd "$work" && echo "$sum  $name.new" | sha256sum -c)
        mv "$work/$name.new" "$work/$name"
    fi
}

fetch monado.tar.xz https://deb.debian.org/debian/pool/main/m/monado/monado_25.0.0+dfsg.orig.tar.xz \
    ddfa1899078173bea3db98034dc8b990df727a169f490896570ff6e3bda72113
fetch onnxruntime.zip https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/1.20.1/microsoft.ml.onnxruntime.1.20.1.nupkg \
    9c32108e9a1c78b090a95c2a219f244dd5f067d4caf68fb0f967103f3f20839c

case "$(uname -m)" in
    aarch64) ort_arch=arm64 ;;
    x86_64) ort_arch=x64 ;; # Offline testing on Linux workstations.
    *) echo 'Mercury supports ARM64 and x86-64 Linux builds' >&2; exit 1 ;;
esac
[[ -d "$work/monado-v25.0.0" ]] || tar -xf "$work/monado.tar.xz" -C "$work"
monado="$work/monado-v25.0.0"
# Apply the adaptation to pristine files so incremental builds can update the patch.
patched="$work/mercury-patch"
sources=(src/xrt/tracking/hand/mercury/hg_sync.cpp src/xrt/tracking/hand/mercury/hg_sync.hpp
         src/xrt/tracking/hand/mercury/kine_lm/lm_main.cpp)
mkdir -p "$patched"
tar -xf "$work/monado.tar.xz" -C "$patched" "${sources[@]/#/monado-v25.0.0/}"
patched="$patched/monado-v25.0.0"
patch -d "$patched" -p1 --fuzz=0 -s -f < "$here/steam-frame-acquisition.patch"
patch -d "$patched" -p1 --fuzz=0 -s -f < "$here/steam-frame-runtime.patch"
patch -d "$patched" -p1 --fuzz=0 -s -f < "$here/steam-frame-quality.patch"
for source in "${sources[@]}"; do
    if ! cmp -s "$patched/$source" "$monado/$source"; then
        cp "$patched/$source" "$monado/$source"
    fi
done
ort="$work/onnxruntime"
mkdir -p "$ort"
unzip -oq "$work/onnxruntime.zip" 'build/native/include/*' "runtimes/linux-$ort_arch/native/*" \
    LICENSE ThirdPartyNotices.txt -d "$ort"

cv="$work/opencv"
cv_licenses="$cv/share/licenses/opencv4"
reuse_opencv=0
if [[ ${FRAMEHANDS_CACHED_OPENCV:-0} == 1 && -f "$cv/lib/cmake/opencv4/OpenCVConfig.cmake" ]]; then
    reuse_opencv=1
fi
if (( ! reuse_opencv )) || [[ ! -s "$cv_licenses/LICENSE" ]]; then
    fetch opencv.tar.gz https://codeload.github.com/opencv/opencv/tar.gz/refs/tags/4.10.0 \
        b2171af5be6b26f7a06b1229948bbb2bdaa74fcf5cd097e0af6378fce50a6eb9
fi
if (( ! reuse_opencv )); then
    [[ -d "$work/opencv-4.10.0" ]] || tar -xf "$work/opencv.tar.gz" -C "$work"
    cmake -S "$work/opencv-4.10.0" -B "$work/opencv-build" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$cv" -DCMAKE_INSTALL_LIBDIR=lib \
        -DBUILD_SHARED_LIBS=OFF -DBUILD_LIST=core,imgproc,calib3d,features2d,highgui,imgcodecs,video \
        -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_opencv_apps=OFF \
        -DBUILD_JAVA=OFF -DBUILD_ZLIB=ON -DCV_TRACE=OFF -DWITH_PROTOBUF=OFF -DWITH_ADE=OFF \
        -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_LAPACK=OFF -DWITH_OPENCL=OFF -DWITH_TBB=OFF \
        -DWITH_GTK=OFF -DWITH_QT=OFF -DWITH_FFMPEG=OFF -DWITH_GSTREAMER=OFF -DWITH_V4L=OFF \
        -DWITH_JPEG=OFF -DWITH_PNG=OFF -DWITH_TIFF=OFF -DWITH_WEBP=OFF -DWITH_OPENEXR=OFF \
        -DWITH_OPENJPEG=OFF -DWITH_JASPER=OFF -DWITH_GDAL=OFF -DWITH_AVIF=OFF
    cmake --build "$work/opencv-build" --target install --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
fi
# OpenCV's Unix install includes dependency notices but omits its own license.
if [[ ! -s "$cv_licenses/LICENSE" ]]; then
    mkdir -p "$cv_licenses"
    tar -xOf "$work/opencv.tar.gz" opencv-4.10.0/LICENSE > "$cv_licenses/LICENSE.new"
    mv "$cv_licenses/LICENSE.new" "$cv_licenses/LICENSE"
fi

cmake -S "$here" -B "$work/engine" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DMONADO_SOURCE="$monado" -DOpenCV_DIR="$cv/lib/cmake/opencv4" \
    -DONNXRuntime_LIBRARY="$ort/runtimes/linux-$ort_arch/native/libonnxruntime.so" \
    -DONNXRuntime_INCLUDE_DIR="$ort/build/native/include"
cmake --build "$work/engine" --target fh_mercury --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
cmake --install "$work/engine" --prefix "$out"

onnx="$ort/runtimes/linux-$ort_arch/native/libonnxruntime.so"
soname=$(readelf -d "$onnx" | sed -n 's/.*(SONAME).*\[\(libonnxruntime\.so[^]]*\)\].*/\1/p')
[[ -n $soname ]]
cp "$onnx" "$out/$soname"
cp "$ort/runtimes/linux-$ort_arch/native/libonnxruntime_providers_shared.so" "$out/"
mkdir -p "$out/licenses/Monado" "$out/licenses/OpenCV"
cp "$work/monado-v25.0.0/LICENSE" "$work/monado-v25.0.0/LICENSES/"* "$out/licenses/Monado/"
cp "$cv_licenses/"* "$out/licenses/OpenCV/"
cp /usr/share/doc/libeigen3-dev/copyright "$out/licenses/Eigen-copyright"
cp "$ort/LICENSE" "$out/licenses/ONNX-Runtime-LICENSE"
cp "$ort/ThirdPartyNotices.txt" "$out/licenses/ONNX-Runtime-ThirdPartyNotices.txt"
ldd "$out/libfh_mercury.so" | tee "$work/dependencies"
if grep -q 'not found' "$work/dependencies"; then
    echo 'A Mercury runtime library is missing' >&2
    exit 1
fi
