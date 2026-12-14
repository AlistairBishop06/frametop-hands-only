# FrameHands

FrameHands is a standalone fork of [Frametop](https://github.com/DeeJanuz/frametop) that adds camera-based hand tracking to SteamVR on the Steam Frame.

## Videos

https://github.com/user-attachments/assets/c54dd16b-259a-4c39-ab1a-a1fc931f3f94

https://github.com/user-attachments/assets/5018c196-aec9-4d24-bae9-d963316f9b3a

## What it does

- **Aim & Pinch** to click, drag, and tilt floating windows by turning your wrist.
- **Direct Touch** to tap supported panels with your fingertip.
- **Gaze Assisted** lets you choose eye tracking or headset-centre aim. Pinch to click and turn your head to move floating windows. Eye tracking falls back to head aim when needed.
- **Gestures** includes an optional two-fist hold to open or close the SteamVR menu.
- **Calibrate hands** saves a personal fit for each hand and pauses hand input during capture. Use a controller to continue or cancel.
- **Tracking backend** defaults to Automatic with the Quality preset. It uses local Quest 3 models when available and includes UmeTrack for noncommercial use. Mercury and Legacy provide fallbacks. [Model setup](hands/README.md#use-quest-3-or-umetrack-models)
- **Hand Visuals** offers a gallery of hand models, eight colours, adjustable smoothing, and a visibility toggle.
- **Pause During VR Games** automatically pauses tracking in supported local VR games.
- **Advanced Options** previews tracking, camera, visual, and diagnostic settings before you save them.

Hand input is for SteamVR menus and panels.

## Install

On a **Steam Frame** running ARM64 SteamOS, open Konsole in the logged-in steamos session. You need your `sudo` password. Run the installer as `steamos`, not with `sudo`:

```bash
git clone https://github.com/AlistairBishop06/frametop-hands-only.git
cd frametop-hands-only
./install.sh
```

Open **FrameHands** from **+ → Launch Application**. Under **Updates**, choose **Stable** for releases or **Dev** for prereleases. The dashboard shows a notice when a newer build is available.

The first-run tutorial guides you through enabling tracking, calibrating both hands, and choosing your controls and hand appearance. Replay it under **Advanced Options → Other**.

## Uninstall

From the source checkout on the Frame:

```bash
cd ~/frametop-hands-only
./uninstall.sh
```

This removes the FrameHands app, launcher, services, and SteamVR registration while keeping your settings and hand calibration. To also remove those files and cached models, run `./uninstall.sh --config --models`; the script asks before deleting your settings. SteamVR and Frametop are unaffected.
