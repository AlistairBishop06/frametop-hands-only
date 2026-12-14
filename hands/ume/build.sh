#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
ncnn=${NCNN_ROOT:?Run make -C hands ume}
work=$here/../build/ume-deps
out=$here/../build/ume
rev=e5ca07ae9df91d70e44e90c5563a96115c7f9c89
ort_version=1.23.1
ort_sha=e04551ecddfd42e1922c8cb916f5faf2c229ae5edfe2fe883cc1193c52e16a28
case $(uname -m) in
    aarch64) arch=arm64 ;;
    x86_64) arch=x64 ;; # Native offline tests
    *) echo 'Unsupported architecture for the UmeFrame engine' >&2; exit 1 ;;
esac
mkdir -p "$work" "$out/models" "$out/licenses"
src=$work/umeframe-$rev
if [[ ! -f $src/.ready ]] || ! git -C "$src" cat-file -e "$rev^{commit}" 2>/dev/null; then
    mkdir -p "$src"
    git -C "$src" init -q
    git -C "$src" fetch -q --depth 1 https://github.com/Minty245/UmeFrame.git "$rev"
    [[ $(git -C "$src" rev-parse FETCH_HEAD) == "$rev" ]]
    # Export from the commit so builds can use a source tree without touching its installer.
    git -C "$src" archive "$rev" | tar -x -C "$src"
    touch "$src/.ready"
fi

# Apply to pristine files even when the dependency cache contains an earlier patch.
patched=$(mktemp -d "$work/patched.XXXXXX")
trap 'rm -rf "$patched"' EXIT
files=(include/fht/hand.h src/backends/backend.h src/backends/mediapipe/hand_fusion.cpp src/backends/umetrack/umetrack_backend.cpp)
git -C "$src" archive "$rev" "${files[@]}" | tar -x -C "$patched"
patch -d "$patched" -p1 --fuzz=0 -s -f < "$here/stereo-acquisition.patch"
patch -d "$patched" -p1 --fuzz=0 -s -f < "$here/hand-view-count.patch"
for file in "${files[@]}"; do
    if ! cmp -s "$patched/$file" "$src/$file"; then cp "$patched/$file" "$src/$file"; fi
done

ort=$work/ort-$ort_version-$arch
if [[ ! -f $ort/.ready ]]; then
    pkg=$work/onnxruntime-$ort_version.nupkg
    if [[ ! -f $pkg ]]; then
        curl -fLsS --retry 3 -o "$pkg.part" \
            "https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/$ort_version/microsoft.ml.onnxruntime.$ort_version.nupkg"
        mv "$pkg.part" "$pkg"
    fi
    if ! echo "$ort_sha  $pkg" | sha256sum --check --status; then
        rm -f "$pkg"
        echo 'ONNX Runtime package checksum mismatch. Rerun the build to download it again.' >&2
        exit 1
    fi
    mkdir -p "$ort"
    unzip -oq "$pkg" 'build/native/include/*' "runtimes/linux-$arch/native/*" LICENSE ThirdPartyNotices.txt -d "$ort"
    ln -sfn libonnxruntime.so "$ort/runtimes/linux-$arch/native/libonnxruntime.so.1"
    touch "$ort/.ready"
fi
native=$ort/runtimes/linux-$arch/native
runtime="$native/libfh_ume_onnxruntime.so"
if [[ ! -f $runtime ]]; then
    # Mercury uses a different ORT version with the same upstream SONAME.
    # Give this copy its own name so both loaders can coexist in fh-hands.
    cp "$native/libonnxruntime.so" "$runtime.part"
    patchelf --set-soname "$(basename "$runtime")" "$runtime.part"
    mv "$runtime.part" "$runtime"
fi
native_build=$work/native-$arch
cmake -S "$here" -B "$native_build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -U ncnn_DIR \
    -DUMEFRAME="$src" -DORT_INCLUDE="$ort/build/native/include" -DORT_LIBRARY="$runtime" \
    -DNCNN_ROOT="$ncnn"
cmake --build "$native_build"
cp "$native_build/libfh_ume.so" "$runtime" "$native/libonnxruntime_providers_shared.so" "$out/"
rm -f "$out/libonnxruntime.so" "$out/libonnxruntime.so.1"
cp "$src/LICENSE" "$out/licenses/UmeFrame-LICENSE"
cp "$src/third_party/umetrack/LICENSE" "$out/licenses/UmeTrack-LICENSE"
cp "$ncnn/LICENSE.txt" "$out/licenses/ncnn-LICENSE"
cp "$ort/LICENSE" "$out/licenses/ONNXRuntime-LICENSE"
cp "$ort/ThirdPartyNotices.txt" "$out/licenses/ONNXRuntime-ThirdPartyNotices.txt"
cp "$src/third_party/mediapipe/"{README.md,LICENSE,palm_detection_lite.onnx,hand_landmark_lite.onnx} "$out/models/"
cp "$src/third_party/mediapipe/"{palm_detection_lite,hand_landmark_lite}.ncnn.{param,bin} "$out/models/"
bundled=$here/umetrack
(cd "$bundled" && sha256sum --check --strict SHA256SUMS)
mkdir -p "$out/models/umetrack"
cp "$bundled/"{umetrack_1view_int8.onnx,umetrack_2view_int8.onnx,umetrack_scale_int8.onnx,umetrack_hand_model.json,LICENSE,NOTICE.md,SHA256SUMS} \
    "$out/models/umetrack/"
LD_LIBRARY_PATH="$out${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    "$native_build/fh-ume-test" "$out/models" "$out/models/umetrack" 2>&1 | tee "$native_build/smoke.log"
grep -Fq 'palm detector and landmarks in ncnn' "$native_build/smoke.log"
