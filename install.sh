#!/usr/bin/env bash
# Install FrameHands only into the user's home. No Distrobox, Podman, or host packages.
set -euo pipefail
root=$(cd "$(dirname "$0")" && pwd)
app=$HOME/.local/share/framehands/app
units=$HOME/.config/systemd/user
tmp=$(mktemp -d)
stage=
unit_tmp=
cleanup() {
  rm -rf -- "$tmp"
  if [[ -n $unit_tmp ]]; then rm -f -- "$unit_tmp"; fi
  if [[ -n $stage && -d $stage ]]; then rm -rf -- "$stage"; fi
}
trap cleanup EXIT

fail() { echo "FrameHands install: $*" >&2; exit 1; }
[[ $(uname -m) == aarch64 ]] || fail 'aarch64 Steam Frame required'
grep -qi steamos /etc/os-release || fail 'SteamOS was not detected'
[[ -f /opt/steamvr/bin/linuxarm64/libopenvr_api.so ]] || fail 'SteamVR ARM64 OpenVR library is missing'
[[ -r /persist/xrservice.json && -r /persist/device_config.json ]] ||
  fail 'Steam Frame camera calibration files are missing'
command -v systemctl >/dev/null || fail 'systemd user services are required'
command -v getcap >/dev/null || fail 'getcap is required to verify camera capabilities'
reg=/opt/steamvr/bin/linuxarm64/vrpathreg
[[ -x $reg ]] || fail 'SteamVR driver registration tool is missing'
uid=$(id -u)
(( uid != 0 )) || fail 'run ./install.sh as the steamos user, without sudo (the installer requests sudo only for setcap)'
command -v sudo >/dev/null || fail 'sudo is required to set camera capabilities'
# An SSH or remote-desktop shell may omit these variables even when the user's
# systemd manager is running. Use that manager's existing bus, never a root bus.
if [[ -n ${XDG_RUNTIME_DIR:-} && -S $XDG_RUNTIME_DIR/bus ]]; then
  runtime_dir=$XDG_RUNTIME_DIR
elif [[ -S /run/user/$uid/bus ]]; then
  runtime_dir=/run/user/$uid
else
  fail "the steamos user service bus is unavailable (/run/user/$uid/bus). Log into the Frame's SteamOS session as steamos and rerun ./install.sh without sudo"
fi
export XDG_RUNTIME_DIR=$runtime_dir
export DBUS_SESSION_BUS_ADDRESS=unix:path=$runtime_dir/bus
systemctl --user show-environment >/dev/null 2>&1 ||
  fail 'cannot reach the steamos user service manager; run ./install.sh from a steamos session without sudo'
[[ ! -L $app ]] || fail 'FrameHands app path is a symlink; refusing to replace it'
for unit in framehands-camd.service framehands-track.service framehands-view.service framehands-input.service framehands-dashboard.service framehands-watchdog.service framehands-game-monitor.service; do
  file=$units/$unit
  # An older failed install could leave this new unit as a zero-byte file:
  # the shell created the redirection target before sed found the missing file.
  if [[ -f $file && ( $unit != framehands-game-monitor.service || -s $file ) ]] && ! grep -Fq "$app/" "$file"; then
    fail "$file exists and does not belong to this FrameHands install"
  fi
done
for unit in frametop-camd.service frametop-hands.service frametop-handview.service frametop-pointer.service; do
  if systemctl --user is-active --quiet "$unit"; then
    fail "$unit is running. Stop Frametop hand tracking before installing FrameHands; it will not be changed."
  fi
done

source_dir=$root
downloaded_release=0
if [[ ! -x $root/hands/build/fh-camd || ! -x $root/hands/build/fh-hands || ! -x $root/renderer/build/framehands-view || ! -x $root/pointer/build/fh-input || ! -f $root/pointer/build/driver_fh_pointer.so || ! -x $root/dashboard/build/framehands-dashboard ]]; then
  downloaded_release=1
  command -v git >/dev/null || fail 'prebuilt binaries are missing; install from a FrameHands release archive'
  remote=$(git -C "$root" remote get-url origin 2>/dev/null || true)
  case $remote in
    https://github.com/*) repo=${remote#https://github.com/} ;;
    git@github.com:*) repo=${remote#git@github.com:} ;;
    *) fail 'cannot find the fork release; download its framehands-aarch64.tar.gz and run install.sh from it' ;;
  esac
  repo=${repo%.git}
  [[ $repo =~ ^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$ ]] || fail 'unexpected GitHub remote'
  url=https://github.com/$repo/releases/latest/download
  echo "Downloading prebuilt FrameHands from $repo"
  curl -fL --retry 3 -o "$tmp/framehands-aarch64.tar.gz" "$url/framehands-aarch64.tar.gz" ||
    fail 'no prebuilt release is available for this fork'
  curl -fL --retry 3 -o "$tmp/SHA256SUMS" "$url/SHA256SUMS" || fail 'release checksum is missing'
  (cd "$tmp" && grep -E '^[0-9a-f]{64}  framehands-aarch64.tar.gz$' SHA256SUMS | sha256sum -c --status) ||
    fail 'release checksum failed'
  if tar -tzf "$tmp/framehands-aarch64.tar.gz" | grep -Eq '(^/|(^|/)\.\.(/|$))'; then
    fail 'release archive has unsafe paths'
  fi
  if tar -tvzf "$tmp/framehands-aarch64.tar.gz" | grep -Eq '^[lh]'; then
    fail 'release archive contains links'
  fi
  mkdir "$tmp/release"
  tar -xzf "$tmp/framehands-aarch64.tar.gz" -C "$tmp/release"
  source_dir=$tmp/release
fi

for bin in hands/build/fh-camd hands/build/fh-hands renderer/build/framehands-view pointer/build/fh-input; do
  [[ -x $source_dir/$bin ]] || fail "$bin is missing from the release"
done
[[ -f $source_dir/pointer/build/driver_fh_pointer.so ]] || fail 'the SteamVR input driver is missing'
[[ -x $source_dir/dashboard/build/framehands-dashboard ]] || fail 'the dashboard controller is missing'
[[ -f $source_dir/scripts/framehands-updater.py ]] || fail 'the release updater is missing'
[[ -f $source_dir/hands/models/student/hand.ncnn.bin ]] ||
  fail 'the pinned fine-tuned models are missing from the release'
[[ -f $source_dir/hands/models/ncnn/hand.ncnn.bin ]] || fail 'the stock fallback model is missing'
for unit in framehands-camd.service framehands-track.service framehands-view.service framehands-input.service framehands-dashboard.service framehands-watchdog.service framehands-game-monitor.service; do
  [[ -f $source_dir/services/$unit ]] ||
    fail "the published release is older than this installer (missing $unit); publish a release built from this commit before retrying"
done
if (( downloaded_release )) && [[ -f $source_dir/.framehands-source-commit ]]; then
  expected=$(git -C "$root" rev-parse HEAD 2>/dev/null || true)
  actual=$(<"$source_dir/.framehands-source-commit")
  [[ -z $expected || $actual == "$expected" ]] ||
    fail "the published release was built from $actual, but this checkout is $expected; publish this commit before retrying"
fi

stage=$HOME/.local/share/framehands/app.new.$$
mkdir -p "$HOME/.local/share/framehands"
[[ ! -e $stage && ! -L $stage ]] || fail 'temporary install path already exists'
mkdir -m 700 "$stage"
mkdir -p "$stage/hands/build" "$stage/hands/camd" "$stage/renderer/build" "$stage/renderer/assets" "$stage/pointer/build" "$stage/pointer/driver/fh_pointer/bin/linuxarm64" "$stage/config" "$stage/services" "$stage/licenses" "$stage/dashboard/build" "$stage/dashboard/assets" "$stage/scripts"
cp -a "$source_dir/hands/build/fh-camd" "$source_dir/hands/build/fh-hands" "$stage/hands/build/"
cp -a "$source_dir/hands/camd/LICENSE.FrameEyeCameraFeed" "$stage/hands/camd/"
if [[ -f $source_dir/licenses/jsoncpp-LICENSE ]]; then
  cp -a "$source_dir/licenses/jsoncpp-LICENSE" "$stage/licenses/"
else
  cp -a "$source_dir/hands/build/jsoncpp/src/jsoncpp-89e2973c754a9c02a49974d839779b151e95afd6/LICENSE" \
    "$stage/licenses/jsoncpp-LICENSE"
fi
cp -a "$source_dir/hands/models" "$stage/hands/"
if [[ -f $source_dir/hands/mercury/fetch-models.py ]]; then
  [[ -f $source_dir/hands/build/mercury/libfh_mercury.so ]] || fail 'the Mercury tracker library is missing'
  mkdir -p "$stage/hands/mercury"
  cp -a "$source_dir/hands/build/mercury" "$stage/hands/build/"
  cp "$source_dir/hands/mercury/fetch-models.py" "$stage/hands/mercury/"
  if ! python3 "$stage/hands/mercury/fetch-models.py"; then
    printf '%s\n' 'FrameHands will use legacy tracking. Rerun the installer to retry the Mercury model download.' >&2
  fi
fi
if [[ -d $source_dir/hands/build/ume ]]; then
  for file in libfh_ume.so libfh_ume_onnxruntime.so models/palm_detection_lite.onnx models/hand_landmark_lite.onnx; do
    [[ -s $source_dir/hands/build/ume/$file ]] || fail "the UmeFrame tracking engine is incomplete ($file)"
  done
  cp -a "$source_dir/hands/build/ume" "$stage/hands/build/"
fi
cp -a "$source_dir/renderer/build/framehands-view" "$stage/renderer/build/"
cp -a "$source_dir/dashboard/build/framehands-dashboard" "$stage/dashboard/build/"
cp -a "$source_dir/dashboard/assets/InterVariable.ttf" "$source_dir/dashboard/assets/Inter-LICENSE.txt" "$stage/dashboard/assets/"
if [[ -f $source_dir/config/hand-models.tsv ]]; then
  cp -a "$source_dir/config/hand-models.tsv" "$stage/config/"
  cp -a "$source_dir/dashboard/assets/hand-model-previews.rgb" "$stage/dashboard/assets/"
fi
cp -a "$source_dir/renderer/assets/hands" "$stage/renderer/assets/"
cp -a "$source_dir/pointer/build/fh-input" "$stage/pointer/build/"
# Older release bundles predate eye aim.
if [[ -d $source_dir/pointer/actions ]]; then cp -a "$source_dir/pointer/actions" "$stage/pointer/"; fi
cp -a "$source_dir/pointer/driver/fh_pointer/". "$stage/pointer/driver/fh_pointer/"
cp -a "$source_dir/pointer/build/driver_fh_pointer.so" "$stage/pointer/driver/fh_pointer/bin/linuxarm64/"
cp -a "$source_dir/config/default.conf" "$stage/config/"
if [[ -f $source_dir/config/advanced-options.tsv ]]; then
  cp -a "$source_dir/config/advanced-options.tsv" "$stage/config/"
fi
cp -a "$source_dir/services/". "$stage/services/"
cp -a "$source_dir/framehands" "$stage/framehands"
cp -a "$source_dir/scripts/framehands-updater.py" "$stage/scripts/"
if [[ -f $source_dir/.framehands-release-tag ]]; then
  cp -a "$source_dir/.framehands-release-tag" "$stage/"
fi
cp -a "$source_dir/LICENSE" "$stage/LICENSE"
chmod 755 "$stage/framehands"
mkdir -p "$HOME/.config/framehands" "$HOME/.local/bin" "$units"
chmod 700 "$HOME/.config/framehands"
if [[ ! -e $HOME/.config/framehands/config ]]; then
  cp "$stage/config/default.conf" "$HOME/.config/framehands/config"
  chmod 600 "$HOME/.config/framehands/config"
fi

# Set capabilities only on our copy. ft-camd drops them after attaching to XRService.
caps=cap_sys_ptrace,cap_perfmon,cap_dac_read_search+ep
if [[ $(id -u) == 0 ]]; then
  setcap "$caps" "$stage/hands/build/fh-camd"
else
  if [[ ${FRAMEHANDS_NONINTERACTIVE:-0} == 1 ]]; then
    if [[ ${FRAMEHANDS_SUDO_FD:-} == 3 ]]; then
      sudo -S -p '' setcap "$caps" "$stage/hands/build/fh-camd" <&3 || fail 'camera capabilities could not be set'
    else
      sudo -n setcap "$caps" "$stage/hands/build/fh-camd" || fail 'camera capabilities could not be set without a password prompt'
    fi
  else
    sudo setcap "$caps" "$stage/hands/build/fh-camd" || fail 'camera capabilities could not be set'
  fi
fi
getcap "$stage/hands/build/fh-camd" | grep -q cap_sys_ptrace || fail 'camera capabilities were not applied'

# From here, only FrameHands units are changed. A failed upgrade restores the old app.
systemctl --user stop framehands-watchdog.service framehands-game-monitor.service framehands-dashboard.service framehands-input.service framehands-view.service framehands-track.service framehands-camd.service 2>/dev/null || true
old=$HOME/.local/share/framehands/app.old.$$
if [[ -e $app ]]; then mv "$app" "$old"; fi
mkdir -p "$stage/dashboard"
# SteamVR's ARM64 application launcher requires binary_path_linux_arm.
# This app can be launched from SteamVR's overlay app menu as well as its own tab.
cat > "$stage/dashboard/launch.sh" <<EOF
#!/bin/sh
exec "$app/framehands" run-dashboard
EOF
chmod 755 "$stage/dashboard/launch.sh"
FRAMEHANDS_APP="$app" FRAMEHANDS_STAGE="$stage" python3 - <<'PYMANIFEST'
import json, os
from pathlib import Path
app = Path(os.environ['FRAMEHANDS_APP'])
manifest = {'source': 'builtin', 'applications': [{
    'app_key': 'framehands.dashboard', 'launch_type': 'binary',
    'binary_path_linux_arm': str(app / 'dashboard/launch.sh'),
    'binary_path_linux': str(app / 'dashboard/launch.sh'),
    'is_dashboard_overlay': True,
    'strings': {'en_us': {'name': 'FrameHands', 'description': 'Hand tracking controls'}}}]}
(Path(os.environ['FRAMEHANDS_STAGE']) / 'dashboard/framehands.vrmanifest').write_text(json.dumps(manifest, indent=2) + '\n')
PYMANIFEST
mv "$stage" "$app"
for unit in framehands-camd.service framehands-track.service framehands-view.service framehands-input.service framehands-dashboard.service framehands-watchdog.service framehands-game-monitor.service; do
  unit_tmp=$(mktemp "$units/.framehands-unit.XXXXXX")
  sed "s|@ROOT@|$app|g" "$app/services/$unit" > "$unit_tmp"
  mv "$unit_tmp" "$units/$unit"
  unit_tmp=
done
ln -sfn "$app/framehands" "$HOME/.local/bin/framehands"
systemctl --user daemon-reload
mkdir -p "$tmp/no-open"
printf '#!/bin/sh\nexit 0\n' > "$tmp/no-open/xdg-open"
chmod 755 "$tmp/no-open/xdg-open"
register_driver() {
  env PATH="$tmp/no-open:$PATH" XDG_CONFIG_HOME="$HOME/.config" \
    LD_LIBRARY_PATH=/opt/steamvr/bin/linuxarm64 "$reg" adddriver "$app/pointer/driver/fh_pointer"
}
if ! register_driver || ! "$app/framehands" sync; then
  echo 'FrameHands install: service activation failed; restoring the previous install' >&2
  systemctl --user stop framehands-watchdog.service framehands-game-monitor.service framehands-dashboard.service framehands-input.service framehands-view.service framehands-track.service framehands-camd.service 2>/dev/null || true
  rm -rf -- "$app"
  if [[ -d $old ]]; then
    mv "$old" "$app"
    for unit in framehands-camd.service framehands-track.service framehands-view.service framehands-input.service framehands-dashboard.service framehands-watchdog.service framehands-game-monitor.service; do
      if [[ -f $app/services/$unit ]]; then
        unit_tmp=$(mktemp "$units/.framehands-unit.XXXXXX")
        sed "s|@ROOT@|$app|g" "$app/services/$unit" > "$unit_tmp"
        mv "$unit_tmp" "$units/$unit"
        unit_tmp=
      else
        rm -f "$units/$unit"
      fi
    done
    ln -sfn "$app/framehands" "$HOME/.local/bin/framehands"
    systemctl --user daemon-reload
    "$app/framehands" sync || true
  else
    env XDG_CONFIG_HOME="$HOME/.config" LD_LIBRARY_PATH=/opt/steamvr/bin/linuxarm64 \
      "$reg" removedriver "$app/pointer/driver/fh_pointer" 2>/dev/null || true
    for unit in framehands-camd.service framehands-track.service framehands-view.service framehands-input.service framehands-dashboard.service framehands-watchdog.service framehands-game-monitor.service; do rm -f "$units/$unit"; done
    rm -f "$HOME/.local/bin/framehands"
    systemctl --user daemon-reload
  fi
  exit 1
fi
if [[ -d $old ]]; then
  old_bin=$old/hands/build/fh-camd
  if [[ -f $old_bin ]] && getcap "$old_bin" | grep -q cap_sys_ptrace; then
    if [[ $(id -u) == 0 ]]; then
      setcap -r "$old_bin"
    elif [[ ${FRAMEHANDS_SUDO_FD:-} == 3 ]]; then
      sudo -S -p '' setcap -r "$old_bin" <&3
    else
      sudo setcap -r "$old_bin"
    fi
  fi
  rm -rf "$old"
fi
# Frame Launcher: SteamOS Launch Application (+) desktop entry
# The + menu scans XDG .desktop entries, not SteamVR .vrmanifest files.
launcher_dir="$HOME/.local/share/applications"
mkdir -p "$launcher_dir"
cat > "$launcher_dir/framehands-dashboard.desktop" <<EOF
[Desktop Entry]
Version=1.0
Type=Application
Name=FrameHands
Comment=Enable or disable hand tracking
Exec=$app/dashboard/launch.sh
Icon=preferences-system
Terminal=false
Categories=Utility;
EOF
chmod 644 "$launcher_dir/framehands-dashboard.desktop"

# FrameHands SteamOS application launcher
launcher_dir="$HOME/.local/share/applications"
mkdir -p "$launcher_dir"
cat > "$launcher_dir/framehands-dashboard.desktop" <<EOF
[Desktop Entry]
Version=1.0
Type=Application
Name=FrameHands
Comment=Hand tracking controls
Exec=$app/dashboard/launch.sh
Icon=preferences-system
Terminal=false
Categories=Utility;
EOF
chmod 644 "$launcher_dir/framehands-dashboard.desktop"

echo 'FrameHands installed. Restart SteamVR normally to load its input driver, then run: ~/.local/bin/framehands status'
