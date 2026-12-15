# FrameHands

FrameHands is a standalone fork of [Frametop](https://github.com/DeeJanuz/frametop) that adds camera-based hand tracking to SteamVR on the Steam Frame.

## Videos

https://github.com/user-attachments/assets/c54dd16b-259a-4c39-ab1a-a1fc931f3f94

https://github.com/user-attachments/assets/5018c196-aec9-4d24-bae9-d963316f9b3a

https://github.com/user-attachments/assets/d31556e3-e168-478f-afe6-6e1b06d02231


## What it does

- **Aim & Pinch** to click, drag, and tilt floating windows by turning your wrist.
- **Direct Touch** to tap or swipe horizontally and vertically on supported panels with either index finger. A dot shows where you will tap, and a ripple confirms the click. Enable the optional tap sound under **Advanced Options → Other**.
- **Gaze Assisted** lets you choose eye tracking or headset-centre aim. Pinch to click and turn your head to move floating windows. Eye tracking falls back to head aim when needed.
- **Gestures** can open a quick menu when you hold both fists for about a second. Choose what appears under **Quick menu options** and which hand holds it under **Advanced Options → Pointer**. Use your other hand to select.
- **Calibrate hands** saves a personal fit for each hand and pauses hand input during capture. Use a controller to continue or cancel.
- **Tracking backend** defaults to bundled UmeTrack with the Quality preset. UmeTrack is available for noncommercial use. Quest 3 can use local model files. Mercury and Legacy provide fallbacks. [Model setup](hands/README.md#use-quest-3-or-umetrack-models)
- **Hand Visuals** offers a gallery of hand models, eight colours, adjustable smoothing, and a visibility toggle.
- **Pause During VR Games** automatically pauses tracking in supported local VR games.
- **Advanced Options** previews tracking, camera, visual, and diagnostic settings before you save them.

Hand input is for SteamVR menus and panels.

## Install

Open Konsole in the logged-in SteamOS session and run the installer as `steamos`. No administrator password is needed.

```bash
git clone https://github.com/AlistairBishop06/frametop-hands-only.git
cd frametop-hands-only
./install.sh
```

Restart SteamVR when ready to load the camera hook and input driver. If you're upgrading from a release that asks for a password, run the new release's installer once to switch to password-free updates.

Open **FrameHands** from **+ → Launch Application**. Under **Updates**, choose **Stable** for releases or **Dev** for prereleases. The dashboard shows a notice when a newer build is available.

The first-run tutorial covers tracking, calibration, interaction, hand visuals, and the quick menu. Replay it under **Advanced Options → Other**.

## Uninstall

From the source checkout on the Frame:

```bash
cd ~/frametop-hands-only
./uninstall.sh
```

This removes the app, launcher, services, and SteamVR registration and keeps your settings and calibration. To remove those files and cached models as well, run `./uninstall.sh --config --models`. Restart SteamVR when ready to unload the FrameHands camera hook.
