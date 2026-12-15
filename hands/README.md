# Hand tracking pipeline

FrameHands builds a read-only camera hook from the pinned [UmeFrame camera tap](https://github.com/Minty245/UmeFrame/blob/e5ca07ae9df91d70e44e90c5563a96115c7f9c89/docs/CAMTAP.md). Its user-level SteamVR drop-in loads the hook in XRService, where it passes camera buffers to `fh-camera-receiver` through a private Unix socket. XRService still owns the cameras and their settings. The receiver keeps the existing `/run/user/$UID/framehands/cam-ring` format (`camd/fhring.h`) and exits when hand tracking is switched off. The hook remains idle until the receiver returns.

`fh-hands` reads the ring and the Frame's factory calibration from `/persist/xrservice.json` and `/persist/device_config.json`. All backends write the same hand and gesture formats using the sequence locks in `include/fh_shm.hpp`. FrameHands uses those formats for Aim & Pinch, Direct Touch, gaze, window manipulation, gesture rules and hand visuals.

## Use Quest 3 or UmeTrack models

Choose **Advanced Options → Tracking → Tracking backend**. New installs start with **UmeTrack** and the **Quality** preset. The release includes UmeTrack's public research weights for noncommercial use. **Automatic** tries local Quest 3 weights, then UmeTrack, then Mercury and Legacy. Existing installs retain their saved settings. To use the new default on an existing install, select **UmeTrack**. Set **Tracking cameras** to **Mono** for UmeFrame. It processes up to four synchronized mono cameras, with capture-time headset poses from FrameHands' SteamVR input helper when available. A colour-only camera configuration uses Mercury.

FrameHands checks its model cache and the existing UmeFrame model folder at `~/.local/share/frame-hand-tracking/models/umetrack` before using the bundled UmeTrack weights. The folders below are for manually supplied models.

If UmeTrack has yet to acquire a hand or has lost it, FrameHands can use a detection from its own stereo models to start UmeTrack on the same camera frames. UmeTrack then estimates the pose from the images.

UmeFrame stays headset-relative until the head-pose feed is stable and keeps its current reference through brief gaps. The tracker journal reports the loaded model folder and any cameras skipped for missing or invalid intrinsics.

UmeFrame tracking uses the synchronized side-camera pair and includes upper-camera frames from the same exposure. If the side pair falls behind, it can use a fresh set from the remaining mono cameras and return to the side pair once it recovers. **Balanced** and **Quality** run inference at the available camera cadence. **Power** can skip inference when the hand is steady. In **Quality** with **Fit a hand skeleton** enabled, FrameHands checks individual finger bends against two synchronized views when there is enough time in the tracking interval. It applies corrections to the overlay skeleton and keeps the model's measured pose for gesture detection. **Quality** uses the Quest 3 FP16 split backbone if its files are present. It can also use the optional `emm_v1_q.onnx` motion model to keep crops centred during fast movement. The overlay responds to sustained bends independently for each finger and filters stationary jitter. **Interpolate the hand overlay** and the smoothing slider control the rendered result.

| Model | FrameHands folder | Required files |
| --- | --- | --- |
| Quest 3 | `~/.cache/framehands/models/ume/quest3` | `hand_model.json` and `fwdpe_1view_int8.onnx` plus `fwdpe_2view_int8.onnx`, or both float variants |
| UmeTrack | `~/.cache/framehands/models/ume/umetrack` | `umetrack_hand_model.json`, `umetrack_1view_int8.onnx`, and `umetrack_2view_int8.onnx` |

To use Quest 3, run the [UmeFrame Quest 3 model tools](https://github.com/Minty245/UmeFrame/tree/e5ca07ae9df91d70e44e90c5563a96115c7f9c89/docs/meta_runtime/tools) on your PC with your own firmware copy. Copy the prepared files to the Frame, including the matching scale model and `det_v81_int8.onnx` if available. Keep any matching `*_backbone_int8.ncnn.param`, `*_backbone_int8.ncnn.bin`, and `*_head.onnx` files next to the full models. The tracker uses those split files automatically and can fall back to the full ONNX models. If the tracker was already running, restart it when the headset is idle. The tracker journal identifies the model and inference engine. Keep the prepared Quest 3 weights local to your installation.

**Monado Mercury** processes a synchronized stereo pair on the CPU. It normally starts with the side pair and can switch to the upper or calibrated colour pair. The installer fetches Mercury's pinned weights into `~/.cache/framehands/models/mercury`. If Mercury is unavailable, FrameHands uses Legacy. Legacy still uses all available configured camera views and includes the stock and fine-tuned ncnn models. The **Legacy tracking model** and **Legacy custom model directory** options configure the ncnn detector, which also supplies calibration measurements.

Run `bash scripts/build.sh` from the repository root on ARM64 Linux. The build dependencies are listed in `.github/workflows/release.yml`. The release packages the pinned Mercury and UmeFrame runtimes, the Apache-licensed MediaPipe detector and landmark models, and the pinned UmeTrack INT8 models. See the [UmeTrack model notice](ume/umetrack/NOTICE.md) for provenance and CC BY-NC 4.0 terms.

**Calibrate hands** collects a steady open-palm view and a second view with the wrist tilted for each hand. Hand input is paused from the countdown through the hand switch and capture. Use a controller to continue or cancel. After the second angle registers, adjust your hand to show any fingers that were hidden. All backends use clean stereo landmarks from the Frame-trained detector for calibration. For UmeFrame, the saved fit applies to the published skeleton while pinch detection uses the model's measured pose. Every bone must have enough samples before the new pair is saved to `~/.config/framehands/hand-calibration`. **Restore automatic calibration** clears the saved profile.

## Measure tracking performance on the Frame

```sh
journalctl --user -u framehands-track.service -n 50 --no-pager
```

The journal identifies the active tracking backend. Each status report shows camera sets per second, tracker step time, dequeue-to-publication latency (median and 95th percentile), CPU use and stereo residual in millimetres. Legacy also reports separate palm and landmark inference timings. Dequeue to publication runs from the camera broker's dequeue timestamp to the shared hand and gesture data.

After headset standby, system suspend, or a gap in camera delivery, the tracker clears stale capture deadlines and poses. Mercury can use fresh synchronized upper-camera frames if the side pair falls behind, then switch back once side timing is stable. With automatic recovery on, a confirmed wake restarts the enabled FrameHands tracking, camera, hand overlay, and input services once. The watchdog also handles stalls during normal use if the cameras are still delivering frames but publication stays below 4 Hz.

After SteamOS or SteamVR updates, run `framehands doctor` and check that the tracker journal reports the selected backend. Try sleep and wake, both hands, pinches, tracking near the edge of the camera overlap, and holding a hand still while turning your head. For rendering, check `journalctl --user -u framehands-view.service -n 30 --no-pager` with debug logging enabled and compare draws per second while curling the fingers with the wrist still.

**Advanced Options → Tracking → Tracking rate limit** previews a 15–60 Hz setting without restarting the tracker. The default is 30 Hz. UmeFrame follows the mono camera cadence at settings of 30 Hz and above. Mercury drops to 10 Hz while idle. With **Tracking cameras → Color** and a limit above 30 Hz, Mercury requests the calibrated colour pair at 60 Hz while tracking. Running at 60 Hz requires a fresh synchronized pair and a tracker step within about 16.7 ms. Compare step time and dequeue-to-publication latency with the same lighting and movements.
