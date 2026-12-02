# Hand tracking pipeline

`fh-camd` (`camd/`, derived from Frametop's `ft-camd`) attaches to Steam Frame XRService's existing tracking cameras. It uses the V4L2 dequeue tracepoint and `pidfd_getfd` to read their DMA-BUFs without taking ownership of the cameras. The broker's file capabilities are needed only during setup and are dropped before the frame-copy loop. Its private ring is `/run/user/$UID/framehands/cam-ring` (`camd/fhring.h`).

`fh-hands` reads the ring and the Frame's factory calibration from `/persist/xrservice.json` and `/persist/device_config.json`. The default **Monado Mercury** backend processes a synchronized stereo pair on the CPU and can acquire hands visible to only one camera. It starts with the side pair, can switch to the upper pair during acquisition, and uses the calibrated colour pair in colour-only mode. The Frame-trained detector supplies initial hand regions when Mercury is searching. Mercury publishes its own joint pose and uses well-conditioned stereo fingertip measurements for pinches when available. The `hands` and `gestures` files still use the sequence locks in `include/fh_shm.hpp`.

The installer fetches the two pinned Mercury weights directly from Monado into `~/.cache/framehands/models/mercury`. If they are unavailable, FrameHands starts with the legacy tracker. To retry the download, rerun the installer. To switch back manually, choose **Legacy** under **Advanced Options → Tracking → Tracking backend**. Legacy still uses all available configured views. Its stock and fine-tuned ncnn models ship with the release. The model selector, custom model path, INT8 and MediaPipe-specific tuning apply to Legacy.

Run `bash scripts/build.sh` from the repository root on ARM64 Linux. The build dependencies are listed in `.github/workflows/release.yml`. The build links a private copy of Mercury and bundles its runtime libraries. The source retains offline recording structures used by tests, but no recorder app or upload system is installed.

**Calibrate hands** collects a steady open-palm view and a second view with the wrist tilted for each hand. Hand input is paused from the countdown through the hand switch and capture. Use a controller to continue or cancel. After the second angle registers, adjust your hand to show any fingers that were hidden. Both backends use clean stereo landmarks from the Frame-trained detector. Legacy uses the measured bone lengths and Mercury uses the wrist-to-middle-knuckle length for each hand's scale. Every bone must have enough samples before the new pair is saved to `~/.config/framehands/hand-calibration`. **Restore automatic calibration** clears the saved profile.

## Measure tracking performance on the Frame

```sh
journalctl --user -u framehands-track.service -n 50 --no-pager
```

The journal identifies the active tracking backend. Each status report shows camera sets per second, tracker step time, dequeue-to-publication latency (median and 95th percentile), CPU use and stereo residual in millimetres. Legacy also reports separate palm and landmark inference timings. Dequeue to publication runs from the camera broker's dequeue timestamp to the shared hand and gesture data.

After suspend or a camera clock change, the tracker clears the stale capture deadlines and poses. Mercury can use fresh synchronized upper-camera frames if the side pair falls behind, then switch back once side timing is stable. With automatic recovery on, the watchdog restarts the tracker if the cameras are still delivering frames but publication stays below 4 Hz. A persistent stall can also restart the FrameHands camera broker.

After SteamOS or SteamVR updates, run `framehands doctor` and check that the tracker journal reports Mercury. Try sleep and wake, both hands, pinches, and tracking near the edge of the stereo cameras' overlap.

**Advanced Options → Tracking → Tracking rate limit** previews a 15–60 Hz cap without restarting the tracker. The default is 30 Hz. Mercury drops to 10 Hz while idle. With **Tracking cameras → Color** and a limit above 30 Hz, Mercury requests the calibrated colour pair at 60 Hz while tracking. Running at 60 Hz requires a fresh synchronized pair and a tracker step within about 16.7 ms. Compare step time and dequeue-to-publication latency with the same lighting and movements.
