#!/usr/bin/env python3
"""Read-only SteamOS interface checks after an update. Never starts SteamVR."""
from pathlib import Path
import platform
import sys

ROOT = Path(__file__).resolve().parents[1]
checks = {
    "Steam Frame architecture": platform.machine() == "aarch64",
    "SteamVR OpenVR ARM64 API": Path("/opt/steamvr/bin/linuxarm64/libopenvr_api.so").is_file(),
    "SteamVR driver registration": Path("/opt/steamvr/bin/linuxarm64/vrpathreg").is_file(),
    "XRService camera calibration": Path("/persist/xrservice.json").is_file(),
    "device camera calibration": Path("/persist/device_config.json").is_file(),
}
for name, ok in checks.items():
    print(f"{'ok' if ok else 'MISSING'}: {name}")
if any(not ok for ok in checks.values()):
    print("Retest the camera receiver and calibration before using FrameHands.")
print("Restart SteamVR normally, run framehands doctor, and check that frames arrive. Turn tracking off and on without restarting SteamVR and verify that the camera receiver stops and resumes.")
print("Retest the OpenVR DMA-BUF hand overlay and Room View detection on the headset after a SteamVR update.")
print("Retest the FrameHands driver role handoff, dashboard ray, pinch press/release, and physical controllers after a SteamVR update.")
print("Retest delayed pointer laser selection when opening the dashboard, single-camera hand acquisition, and physical-controller handoff.")
print("Retest dashboard release checks, checksum verification, install failure recovery, and the restart prompt after SteamOS updates.")
print("Retest that game-pause releases virtual pointer inputs, opts out of the hand role, and reports a disconnected pose without restarting SteamVR.")
print("Retest PAUSE_IN_GAMES in SteamVR Home/Aurora, a local game, and a streamed VR game; inspect the scene app key and resume on exit.")
print("Retest Direct Touch overlay discovery, GetTransformForOverlayCoordinates, and fingertip contact on the dashboard and floated panels after a SteamVR update.")
print("Retest fast repeat taps, a brief loss of one camera view during a touch, and taps on an angled panel. Verify that the touch dot and click ripple agree and that a FrameHands dashboard slider can be dragged.")
print("Retest Direct Touch in SteamVR settings, on the Store page, on floating window controls, and on the FrameHands dashboard.")
print("In Direct Touch mode, pinch from beyond touch range and verify the hand laser keeps the same angle before, during, and after the pinch.")
print("Retest headset standby and system suspend. Verify the FrameHands watchdog refreshes the enabled hand services once, and check tracker and renderer rates if movement remains slow.")
print("Retest the Steam taskbar popup, deep taps, both swipe directions, and the optional tap sound on the Frame's active audio output after SteamOS updates.")
print("Retest the FrameHands dashboard and quick menu during repeated taps, slider drags, and quick-menu page changes. Verify the panels stay visible during updates.")
print("Retest Interaction Mode switching, pinch clicks from either hand, and physical-controller handoff.")
print("Retest Gaze Assisted on the Steam Store and floating window controls. Check that vrcmd --overlays lists Steam's menu and floating footer, the dot stays small, and the click lands on the dot.")
print("Retest that the gaze beam stays out of view away from panels, and that floating windows follow head movement during a pinch and stay in place on release.")
print("Retest SteamVR eye gaze availability in the dashboard and on floating panels. Look with your eyes, blink, pinch to click, and verify head aim takes over when eye tracking is unavailable.")
print("Retest opening and closing the Quick Menu with both fists, switching the menu between hands, and selecting with the opposite hand in all interaction modes. Verify the SteamVR dashboard toggle and turning off tracking from the Quick Menu.")
print("Retest small-button clicks, small head movements while holding the hand still, and deliberate pointer sweeps. Then move and tilt a floated panel and check that it keeps its position and tilt after release.")
sys.exit(0 if all(checks.values()) else 1)
