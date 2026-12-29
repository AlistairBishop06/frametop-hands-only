# The rendered hands' models

FrameHands' overlay draws your hands with one of these (`HANDS_VIEW_MODEL` in `~/.config/framehands/config`). Each folder has its source, version, licence and how it was converted in its README, and its licence's text in LICENSE:

| `HANDS_VIEW_MODEL` | Files | From | Licence | Per hand |
|---|---|---|---|---|
| `asset` (the default) | `left.glb`, `right.glb` (this folder) | WebXR Input Profiles' `generic-hand` | MIT, (c) 2019 Amazon | 1360 vertices, 2314 triangles |
| `babylon` | [babylon/](babylon/README.md) | Babylon.js's hand meshes, by Patrick Ryan | CC BY 4.0 (attribution) | 1070, 1808 |
| `mrtk3` | [mrtk3/](mrtk3/README.md) (right; the left mirrored) | MRTK3's OpenXR hand | BSD-3-Clause, (c) 2025 Mixed Reality Toolkit Contributors | 1399, 2794 |
| `godot` | [godot/](godot/README.md) | Godot XR Tools' hands, by DigitalN8m4r3 (Miodrag Sejic) | CC0 1.0 | 1764, 3052 |
| `mrtk2` | [mrtk2/](mrtk2/README.md) | MRTK2's rigged hand | MIT, (c) Microsoft Corporation | 1334, 2664 |
| `valve` | [valve/](valve/README.md) | Valve's textured VR gloves | BSD-3-Clause, (c) Valve Corporation | 3028 vertices |
| `golf` | [golf/](golf/README.md) | MONSTRE Golf Gloves MFS-102 by michael45862922 | CC BY 4.0 (attribution) | decimated, rigged glove mesh |
| `ultraleap` | [ultraleap/](ultraleap/README.md) | Ultraleap's low-poly rigged hands | Apache-2.0, (c) Ultraleap Limited | 808 triangles |
| `oculus` | [oculus/](oculus/README.md) | WebXR Input Profiles' `oculus-hand` | MIT | 1360 vertices |
| `sharpa` | [sharpa/](sharpa/README.md) | Sharpa Wave from MuJoCo Menagerie | Apache-2.0 | Simplified mechanical pieces |

`renderer/tools/hand-asset.py` maps each one's skeleton onto WebXR's 25 hand joints (the names it takes are in its MODELS) and turns them all into `handasset.cpp` (with `renderer/handasset.h` declaring it), which the FrameHands overlay compiles in once (`renderer/handskin.h` poses them). `renderer/build.sh` makes the data file in `renderer/build/` each build; run the script again after changing these files, for the header. `renderer/tools/hand-glb-clean.py` rewrote the converted ones (each README says how).

`robot` and `capsules` are built in code from the tracked hand. `neon` draws the tracked skeleton, `wireframe` outlines the generic hand's mesh, and `fingerless` derives its glove from the same MIT-licensed mesh. The dashboard's **Hand models** gallery includes all of these and the asset presets.

## asset: generic-hand

`left.glb` and `right.glb` are the `generic-hand` profile of the WebXR Input Profiles, unchanged:

- Source: https://github.com/immersive-web/webxr-input-profiles, `packages/assets/profiles/generic-hand/`
- Fetched at commit `f4992299601614adbfefd398dc8e281556bb7444` (2026-04-23) of `main`; the files last changed in `c5356912d0` (2022-12-02, "Adjust bone placement for proper animation"). Package `@webxr-input-profiles/assets` 1.0.19.
- Licence: MIT, Copyright (c) 2019 Amazon: `packages/assets/LICENSE.md` at that commit, copied here as [LICENSE](LICENSE). The repository's top-level licence (W3C Software and Document License) applies "unless otherwise specified in individual packages", and the assets package specifies MIT; its README says "Assets are available under MIT license in .glTF, or .glb formats."
- sha256: `bc67783144944ea1cda54d9247885825ea5fb9d4651469fe7d00be517a5c2b87` left.glb, `291790c14f7f88a7f9bd35330c47392ed8e8d395ae6728f4bb7089f1bc1f2b96` right.glb

Each is one skinned mesh (1360 vertices, 2314 triangles, up to four joints per vertex) on the 25 WebXR hand joints (wrist, thumb metacarpal to tip, and metacarpal to tip for each finger), in metres. The two are separate meshes, not one mirrored, and their nodes' default poses differ from the bind pose (the bind pose comes from the inverse bind matrices).

The gallery also includes the `oculus-hand` profile.
