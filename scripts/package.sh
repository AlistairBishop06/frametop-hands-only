#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$root/dist}
mkdir -p "$out"
out=$(cd "$out" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
if [[ -n ${FRAMEHANDS_PREBUILT:-} ]]; then
    # Promote a verified package from the exact commit. Only the tag changes.
    archive=framehands-aarch64.tar.gz
    (cd "$FRAMEHANDS_PREBUILT" && sha256sum --check --strict SHA256SUMS)
    gzip -dc "$FRAMEHANDS_PREBUILT/$archive" > "$tmp/payload.tar"
    [[ $(tar -xOf "$tmp/payload.tar" ./.framehands-source-commit) == "$(git -C "$root" rev-parse HEAD)" ]]
    tar --delete -f "$tmp/payload.tar" ./.framehands-release-tag
    printf '%s\n' "${GITHUB_REF_NAME:?missing release tag}" > "$tmp/.framehands-release-tag"
    tar --append --mtime='@0' --owner=0 --group=0 --numeric-owner \
        -f "$tmp/payload.tar" -C "$tmp" ./.framehands-release-tag
    gzip -n < "$tmp/payload.tar" > "$out/$archive"
    (cd "$out" && sha256sum "$archive" > SHA256SUMS)
    echo "$out/$archive"
    exit 0
fi
mkdir -p "$tmp/hands/build" "$tmp/hands/camd" "$tmp/hands/models" "$tmp/renderer/build" "$tmp/renderer/assets" "$tmp/pointer/build" "$tmp/pointer/driver/fh_pointer/bin/linuxarm64" "$tmp/config" "$tmp/services" "$tmp/licenses" "$tmp/dashboard/build" "$tmp/dashboard/assets" "$tmp/scripts"
cp "$root/hands/build/fh-camera-receiver" "$root/hands/build/libframehands-camera.so" \
    "$root/hands/build/FrameHands-camera-UmeFrame-LICENSE" "$root/hands/build/fh-hands" "$tmp/hands/build/"
cp -a "$root/hands/build/mercury" "$tmp/hands/build/"
cp -a "$root/hands/build/ume" "$tmp/hands/build/"
(cd "$tmp/hands/build/ume/models/umetrack" && sha256sum --check --strict SHA256SUMS)
mkdir -p "$tmp/hands/mercury"
cp "$root/hands/mercury/fetch-models.py" "$tmp/hands/mercury/"
cp "$root/hands/camd/LICENSE.FrameEyeCameraFeed" "$tmp/hands/camd/"
cp "$root/hands/build/jsoncpp/src/jsoncpp-89e2973c754a9c02a49974d839779b151e95afd6/LICENSE" "$tmp/licenses/jsoncpp-LICENSE"
cp -a "$root/hands/models/ncnn" "$root/hands/models/student" "$tmp/hands/models/"
cp "$root/hands/models/NOTICE" "$tmp/hands/models/"
cp "$root/hands/models.pin" "$tmp/hands/"
cp "$root/renderer/build/framehands-view" "$tmp/renderer/build/"
cp "$root/dashboard/build/framehands-dashboard" "$tmp/dashboard/build/"
cp "$root/dashboard/assets/InterVariable.ttf" "$root/dashboard/assets/Inter-LICENSE.txt" "$tmp/dashboard/assets/"
cp "$root/dashboard/assets/hand-model-previews.rgb" "$tmp/dashboard/assets/"
cp -a "$root/renderer/assets/hands" "$tmp/renderer/assets/"
# The original Sketchfab export is kept in the repository for asset regeneration, not needed at runtime.
rm -f "$tmp/renderer/assets/hands/golf/source.glb"
cp "$root/pointer/build/fh-input" "$root/pointer/build/driver_fh_pointer.so" "$tmp/pointer/build/"
cp "$root/pointer/build/touch.wav" "$tmp/pointer/build/"
cp -a "$root/pointer/actions" "$tmp/pointer/"
cp -a "$root/pointer/driver/fh_pointer/". "$tmp/pointer/driver/fh_pointer/"
cp "$root/pointer/build/driver_fh_pointer.so" "$tmp/pointer/driver/fh_pointer/bin/linuxarm64/"
cp "$root/config/default.conf" "$tmp/config/"
cp "$root/config/advanced-options.tsv" "$tmp/config/"
cp "$root/config/hand-models.tsv" "$tmp/config/"
cp "$root/services/"*.service "$tmp/services/"
cp "$root/framehands" "$root/install.sh" "$root/uninstall.sh" "$root/README.md" "$root/LICENSE" "$tmp/"
cp "$root/scripts/framehands-updater.py" "$root/scripts/camera-hook.py" "$tmp/scripts/"
printf '%s\n' "${GITHUB_REF_NAME:-v0.0.0}" > "$tmp/.framehands-release-tag"
git -C "$root" rev-parse HEAD > "$tmp/.framehands-source-commit"
tar --sort=name --mtime='@0' --owner=0 --group=0 --numeric-owner \
    -C "$tmp" -czf "$out/framehands-aarch64.tar.gz" .
tar -tzf "$out/framehands-aarch64.tar.gz" > "$tmp/manifest"
for required in install.sh framehands .framehands-source-commit .framehands-release-tag scripts/framehands-updater.py scripts/camera-hook.py \
    hands/build/fh-camera-receiver hands/build/libframehands-camera.so hands/build/FrameHands-camera-UmeFrame-LICENSE hands/build/fh-hands \
    hands/models/student/hand.ncnn.bin hands/models/ncnn/hand.ncnn.bin hands/mercury/fetch-models.py \
    hands/build/mercury/libfh_mercury.so hands/build/mercury/licenses/Monado/BSL-1.0.txt hands/build/mercury/licenses/OpenCV/LICENSE \
    hands/build/ume/libfh_ume.so hands/build/ume/libfh_ume_onnxruntime.so hands/build/ume/libonnxruntime_providers_shared.so \
    hands/build/ume/licenses/UmeFrame-LICENSE hands/build/ume/licenses/UmeTrack-LICENSE hands/build/ume/licenses/ONNXRuntime-LICENSE hands/build/ume/licenses/ONNXRuntime-ThirdPartyNotices.txt \
    hands/build/ume/licenses/ncnn-LICENSE \
    hands/build/ume/models/palm_detection_lite.onnx hands/build/ume/models/hand_landmark_lite.onnx hands/build/ume/models/LICENSE \
    hands/build/ume/models/palm_detection_lite.ncnn.param hands/build/ume/models/palm_detection_lite.ncnn.bin \
    hands/build/ume/models/hand_landmark_lite.ncnn.param hands/build/ume/models/hand_landmark_lite.ncnn.bin \
    hands/build/ume/models/umetrack/umetrack_1view_int8.onnx hands/build/ume/models/umetrack/umetrack_2view_int8.onnx \
    hands/build/ume/models/umetrack/umetrack_scale_int8.onnx hands/build/ume/models/umetrack/umetrack_hand_model.json \
    hands/build/ume/models/umetrack/LICENSE hands/build/ume/models/umetrack/NOTICE.md hands/build/ume/models/umetrack/SHA256SUMS \
    renderer/build/framehands-view dashboard/build/framehands-dashboard dashboard/assets/InterVariable.ttf dashboard/assets/Inter-LICENSE.txt dashboard/assets/hand-model-previews.rgb \
    pointer/build/fh-input pointer/build/driver_fh_pointer.so pointer/build/touch.wav pointer/actions/eye-gaze.json pointer/actions/bindings-frame-hmd.json \
    renderer/assets/hands/valve/left.rgba renderer/assets/hands/valve/right.rgba \
    renderer/assets/hands/golf/left.rgba renderer/assets/hands/golf/right.rgba \
    renderer/assets/hands/sharpa/left.rgba renderer/assets/hands/sharpa/right.rgba \
    pointer/driver/fh_pointer/bin/linuxarm64/driver_fh_pointer.so \
    pointer/driver/fh_pointer/driver.vrdrivermanifest config/default.conf config/advanced-options.tsv config/hand-models.tsv \
    services/framehands-input.service services/framehands-game-monitor.service licenses/jsoncpp-LICENSE; do
  grep -Fxq "./$required" "$tmp/manifest" || { echo "release is missing $required" >&2; exit 1; }
done
(cd "$out" && sha256sum framehands-aarch64.tar.gz > SHA256SUMS)
echo "$out/framehands-aarch64.tar.gz"
