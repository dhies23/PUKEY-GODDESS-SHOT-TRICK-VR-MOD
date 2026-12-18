# Unofficial PC VR mod for 《酒鬼女神的酒诡》 (PukeVR)

[简体中文](README.md) · **English**

[Download 0.6.5.8 (full package)](https://github.com/dhies23/PUKEY-GODDESS-SHOT-TRICK-VR-MOD/releases/download/0.6.5.8/PukeVR-0.6.5.8-Universal-VR.7z) · [Release notes and SHA-256](https://github.com/dhies23/PUKEY-GODDESS-SHOT-TRICK-VR-MOD/releases/tag/0.6.5.8)

Turns the PC version into a genuinely playable VR game: true stereo rendering, panels that float in 3D space, white-glove ray pointing and fingertip touch, and a cinema mode for openings and credits.

Unofficial mod. Install and own the game separately. Use the full package above; GitHub's automatic source archives are for developers only.

Windows x64 PC VR. Supports Steam Frame, Valve Index, Quest Touch, HTC Vive Wand, Windows MR and the Khronos Simple layout. Connect the headset and controllers, start SteamVR with it set as the active OpenXR runtime, then run `PukeVR.exe`. Quest requires a PC connection and cannot run this mod standalone. Do not run it alongside older versions; no virtual Xbox controller or ViGEmBus is required.

## What's new in 0.6.5.8

1. **Game 1.0.2 support** — The launcher recognises 1.0.2.3104 (Steam build 27430232) and the previous build 27263398, and stops VR startup on unknown builds. Version 1.0.2 menus automatically use Windows window capture and ignore the legacy `uipipe_override.txt` switch. Search `log/pukevr.log` for `[compat]` to confirm the loaded build.
2. **VR arms (placeholder)** — A two-handed arm module follows the controller poses and feeds the renderer, leaving room for an art pass later. The current shape, colours and materials are provisional, not final art.
3. **Layered UI panels** — The interface no longer sits flat in front of your face. Panels are split along the game's own clipping regions and float at different depths in 3D space, which reads much more like native VR. Cross-boundary draws, fades and panel moves are merged automatically, and pending touches and ray clicks at the old position are cancelled so you do not misclick.
4. **Ray interaction and touch interaction on some buttons** — Aim at a distant button and press trigger or A when the green corner markers appear; press a nearby control directly with your index fingertip, with a green dot showing proximity. Coverage is partial today; completing it is the main 0.7 task.
5. **Sharper image in the headset** — At startup the presenter picks a per-eye target from the capture size and the OpenXR recommendation. A 3840×2160 source with an 1808×1808 recommendation submits 1920×2160 per eye with one-to-one sampling. Magnification stays inside each eye's own crop, so text and UI are noticeably sharper without cross-eye bleed. The window menu panel keeps up to 3840×2160.
6. **Fixes** — Expired pointer targets no longer trigger the default keyboard choice, old touches no longer mask fresh ray clicks, panel clicks pause when a panel disappears, the pose expires or cinema starts, and startup retries once while exit cancels pending launch steps.

## Features

- **Stereo rendering** — OpenXR stereo projection with automatic controller layout selection under SteamVR.
- **Floating 3D interface** — Menus, subtitles, status pages and hands are layered by clipping region instead of pasted onto the view.
- **White-glove hands** — Tailored short white gloves with shirt cuffs and black tuxedo sleeves follow both controllers; ray pointing at distance, fingertip touch up close.
- **Cup selection by ray** — Point with the index finger; a light-blue guide turning green means the game reports a hovered glass. Confirm with a trigger or A; sticks and D-pad still work.
- **Cinema mode** — Opening, standalone comics and illustrations, endings and credits switch to cinema automatically; gameplay and short in-round animations return to stereo immediately.
- **Desktop mirroring** — The desktop shows the left eye in 3D, the full mono frame in cinema, and the original menu width in menus.
- **Direct right-stick navigation** — No grip or modifier needed; the stick must recentre before it switches direction or turns the camera.
- **Six controller layouts** — Steam Frame, Valve Index, Quest Touch, HTC Vive Wand, Microsoft Motion, Khronos Simple.

## Quick start

1. Close older versions of PukeVR and extract the archive **completely** to a new folder you can write to. Do not run it from inside the archive.
2. Connect your headset and controllers to the PC. Quest must be streamed from the PC and cannot run the mod standalone.
3. Start SteamVR, set it as the active OpenXR runtime, run `PukeVR.exe`, pick the game folder, then click **启动游戏** (Start game).

## Controller bindings

| Controller | Confirm / Back | Other controls |
|---|---|---|
| Steam Frame | Right A / B | D-pad or right stick to navigate, X/Y or left/right bumpers for Q/E, View for Back, Menu for Settings |
| Valve Index | Right A / B | Left A/B for Q/E, pressure-sensitive grips |
| Quest Touch | Right A / B | Left X/Y for Q/E, left Menu for O |
| HTC Vive Wand | Right grip / right Menu | Touch the trackpads in place of sticks, left Menu for O |
| Microsoft Motion | Right grip / right Menu | Both sticks, left Menu for O |
| Khronos Simple | Select to click or interact / Menu to go back | Basic actions only, no stick movement or turning |

Either trigger interacts using that hand's pointer. In scenes, A or a trigger sends Space. By default, left grip goes back and right grip sends Enter. Clicking the left or right stick sends Esc or Enter respectively.

In `frame.ini`, X/Y also map to left A/B on Index. LeftGrip and RightGrip control the grips, L3 and R3 control stick clicks, and `[ui]` configures four-way menu navigation. Use letters, ENTER, ESC or SPACE. Leave a value blank to disable it. Restart after editing.

SteamVR controller detection checks both hands. Steam Frame bindings activate automatically. After changing devices, release held buttons and centre the sticks. Mixed types or unavailable Frame data fall back to generic OpenXR input.

## Using the right stick

- **Main menu** — Tilt the right stick to navigate and centre it before the next selection. Right A confirms, or the right grip if there is no A button; a trigger switches back to ray pointing.
- **In game** — Left stick moves; the right stick turns and looks up and down.
- **Cup selection** — The right stick navigates when the foreground game shows the system cursor or the helper detects cup selection. Centre the stick after leaving selection to look around again.
- **If detection fails** — Custom menus with a hidden cursor may go undetected depending on the game version. Use the keyboard arrow keys, or create an empty file named `right_stick_nav` beside the launcher to force navigation until you remove it.

## Known issues

1. **Picking 「与醺儿喝一杯」 in the three-choice step** — Hard to hit on Steam Frame. Press the left controller's D-pad to reset the view, then select with the ray. On other devices, open the VR menu, find the game window and click the glass there with the controller ray.
2. **Some interaction points show no prompt** — The VR camera and the game's real camera differ slightly. Nudge the view with the right stick while standing at the spot and it usually becomes selectable.
3. **Ray and touch interaction are incomplete** — Partially covered by design; targeted for 0.7.
4. **Main-menu panels sit close** — Prefer the buttons for now.
5. **No standalone Steam Frame support** — Play through PC streaming.

## Roadmap

- **0.7** — Finish ray and touch interaction, fix main-menu panel distance and cup-selection hit testing.
- Split game UI into individually placed panels and make more of it controller-driven.
- Full-screen first-person cutscenes without letterboxing, with theatre-style floating frames for text interludes.
- Art pass on the VR arms: tuxedo sleeves, shirt cuffs and white gloves matching the character.
- Compatibility with more game builds.
- Longer term (needs external art assets and the most work): a 3D character model and pink glass, plus physical cards you can pick up.

## Building and testing

Use Windows x64, VS 2022 C++ Build Tools, Windows SDK and Python 3.10. Set `XRI` to the directory containing `openxr/openxr.h`. Run these commands in PowerShell from the repository root.

```powershell
python -m pip install -r requirements.txt pyinstaller
New-Item -ItemType Directory -Force build,vendor
.\source\build_board.bat
.\source\build_frame_probe.bat
.\source\build_game_look.bat
.\source\build_universal_test.bat
.\source\build_check_profiles.bat
.\source\build_delivery_test.bat
.\source\test_spatial.bat
.\source\test_quality.bat
.\source\test_touch.bat
.\build\test_universal.exe
python test_direct.py
python test_glasses.py
python test_desktop.py
python build_apps.py
python package.py
```

Put the base release `PukeVR-0.6.3-Universal-VR.zip` (from the [PukeVR v0.6.3 release](https://github.com/dhies23/PukeVR/releases/tag/v0.6.3)) in `vendor` without renaming it. `build_apps.py` rebuilds the launcher and input helper; `package.py` verifies the base archive's SHA-256 and combines the rebuilt launcher, input helper, arm module and rendering module with the OpenXR loader, injection tools, UI modules, backgrounds and third-party licenses from the base package, writing to `release` plus a `MANIFEST.json` and `.sha256`. For `check_registry.py`, supply the Khronos OpenXR registry at `build/xr.xml`.

Verified locally through read-only gameplay observation, simulated input, projection and offscreen Direct3D rendering; a full headset playthrough is still pending. Useful log markers: `[board]`, `[cinema]`, `[compat]`, `[glass]` in `log/pukevr.log`, `[quality]` in `log/xr_present.log`, and `[hands]` / `[ctrl]` in `out/boot_present.txt`.

## Disclaimer

This is a fan-made, unofficial mod. It is not affiliated with or endorsed by the game's developer or publisher. It contains no game assets and does not include the game itself; buy a legitimate copy before use. Any save, account or hardware issues arising from use are the user's own responsibility.
