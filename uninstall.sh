#!/usr/bin/env bash
set -euo pipefail
app=$HOME/.local/share/framehands/app
units=$HOME/.config/systemd/user
hook=$units/steamvr.service.d/zz-framehands-camera.conf
uid=$(id -u)
(( uid != 0 )) || { echo 'Run this as the SteamOS user.' >&2; exit 1; }
[[ ! -L $app ]] || { echo 'FrameHands app path is a symlink; refusing to uninstall' >&2; exit 1; }
purge_models=0 purge_config=0 yes=0
for arg in "$@"; do
  case $arg in
    --models) purge_models=1 ;;
    --config) purge_config=1 ;;
    --yes) yes=1 ;;
    *) echo 'usage: ./uninstall.sh [--models] [--config] [--yes]' >&2; exit 2 ;;
  esac
done
if [[ -n ${XDG_RUNTIME_DIR:-} && -S $XDG_RUNTIME_DIR/bus ]]; then
  runtime_dir=$XDG_RUNTIME_DIR
elif [[ -S /run/user/$uid/bus ]]; then
  runtime_dir=/run/user/$uid
else
  echo 'Use the logged-in SteamOS user session to uninstall FrameHands.' >&2
  exit 1
fi
export XDG_RUNTIME_DIR=$runtime_dir DBUS_SESSION_BUS_ADDRESS=unix:path=$runtime_dir/bus
exec {install_lock}>"$runtime_dir/framehands-install.lock"
flock -n "$install_lock" || { echo 'Another FrameHands install or uninstall is in progress.' >&2; exit 1; }
systemctl --user show-environment >/dev/null
if (( purge_config && ! yes )); then
  read -r -p 'Delete FrameHands settings and hand calibration in ~/.config/framehands? [y/N] ' answer || answer=
  [[ $answer == y || $answer == Y ]] || purge_config=0
fi
if (( purge_models && ! yes )); then
  read -r -p 'Delete cached FrameHands models? [y/N] ' answer || answer=
  [[ $answer == y || $answer == Y ]] || purge_models=0
fi
for unit in framehands-game-monitor.service framehands-watchdog.service framehands-dashboard.service framehands-input.service framehands-view.service framehands-track.service framehands-camd.service; do
  file=$units/$unit
  if [[ -f $file ]] && grep -Fq "$app/" "$file"; then
    systemctl --user disable --now "$unit" 2>/dev/null || true
    rm -f "$file"
  fi
done
removed_hook=0
if [[ ! -L $hook && -f $hook && $(head -n 1 "$hook") == '# Managed by FrameHands camera hook' ]]; then
  rm -f -- "$hook"
  rmdir -- "${hook%/*}" 2>/dev/null || true
  removed_hook=1
fi
systemctl --user daemon-reload 2>/dev/null || true
if [[ -x $app/dashboard/build/framehands-dashboard ]]; then
  "$app/dashboard/build/framehands-dashboard" --unregister 2>/dev/null || true
fi
reg=/opt/steamvr/bin/linuxarm64/vrpathreg
if [[ -x $reg && -f $app/pointer/driver/fh_pointer/driver.vrdrivermanifest ]]; then
  env XDG_CONFIG_HOME="$HOME/.config" LD_LIBRARY_PATH=/opt/steamvr/bin/linuxarm64 \
    "$reg" removedriver "$app/pointer/driver/fh_pointer" || true
fi
# Remove only our own FrameHands desktop entry.
launcher_file="$HOME/.local/share/applications/framehands-dashboard.desktop"
if [[ -f "$launcher_file" ]] && grep -Fxq "Exec=$app/dashboard/launch.sh" "$launcher_file"; then
  rm -f -- "$launcher_file"
fi
link=$HOME/.local/bin/framehands
if [[ -L $link && $(readlink "$link") == "$app/framehands" ]]; then rm -f "$link"; fi
if [[ -d $app ]]; then rm -rf -- "$app"; fi
if (( purge_models )); then rm -rf -- "$HOME/.cache/framehands/models"; fi
if (( purge_config )); then rm -rf -- "$HOME/.config/framehands"; fi
echo 'FrameHands removed.'
if (( removed_hook )); then echo 'Restart SteamVR when ready to unload the camera hook.'; fi
