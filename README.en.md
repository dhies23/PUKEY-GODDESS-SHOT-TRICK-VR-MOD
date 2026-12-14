# PukeVR 0.6.3 for 《酒鬼女神的酒诡》

[简体中文](README.md) · **English**

[Download for Windows x64](https://github.com/dhies23/PukeVR/releases/download/v0.6.3/PukeVR-0.6.3-Universal-VR.zip) · [Release notes and SHA-256 checksum](https://github.com/dhies23/PukeVR/releases/tag/v0.6.3)

PukeVR is an unofficial PC VR mod. Install the game separately. Use the complete ZIP above. GitHub's automatic source archives are for developers.

## Quick start

1. Close older versions of PukeVR. Extract the entire ZIP to a new folder where you have write access.
2. Connect your headset and controllers to the PC. Quest requires a PC connection and cannot run this mod standalone.
3. Start SteamVR and set it as the active OpenXR runtime. Run `PukeVR.exe`, select the game folder if prompted, then click **启动游戏** (Start game). No virtual Xbox controller or ViGEmBus is required.

## Input fixes

**0.6.3** — Release and press the D-pad again after switching between menus and scenes. The physical D-pad takes priority over simultaneous right-stick navigation. Center the stick to resume using it. During a partial Steam Frame update, PukeVR can reuse a complete sample for up to 50 ms. It ignores invalid button, stick and trigger data.

**0.6.1** — Center a held stick after switching screens to prevent accidental selection or turning. A quick reversal can switch directions directly. Entering a scene cancels queued menu repeats. When focus returns, release and press any held buttons again. Other buttons work immediately.

## Using the right stick

- **Main menu** — Tilt the right stick to navigate. Center it before the next selection. Press right A to confirm or use the right grip if there is no A button. Pull a trigger to point and click.
- **In game** — Move with the left stick and turn or look up and down with the right stick.
- **Cup selection** — The right stick navigates when the foreground game shows the system cursor or the helper detects cup selection. Center the stick after leaving selection to resume looking around. No modifier is required.
- **If detection fails** — Custom menus with a hidden cursor may go undetected depending on the game version. Use the keyboard arrow keys or create an empty file named `right_stick_nav` beside the launcher to force navigation. This disables right-stick camera control until you remove the file.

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

SteamVR controller detection checks both hands. Steam Frame bindings activate automatically. Mixed controller types or unavailable Frame data use generic OpenXR input. After changing devices, release held buttons and center the sticks.

## Diagnostics and test coverage

- Run `test_frame.bat` to monitor Steam Frame for 30 seconds. In `log/frame.log`, `route=Steam Frame` indicates detection, `active=fffff` means all 20 actions are active, and `pressed` lists held buttons.
- `test_controls.bat` simulates Steam Frame and five OpenXR profiles without reading physical controllers. `check_openxr.bat` submits suggested bindings in Index, Touch, Vive, Motion and Simple order. Zero means the runtime accepted the suggestion.
- Search for `[ctrl] profile` in `out/boot_present.txt` after starting the game to see the matched profile. Check `log/pukevr_pad.log` for keyboard and cup selection diagnostics.
- The local SteamVR runtime accepted all five sets of suggestions. Simulations covered input, stick transitions and pointing. Physical in-game testing is incomplete across devices. Other devices depend on compatible profiles exposed by the runtime.

## Building and testing

Use Windows x64, VS 2022 C++ Build Tools, Windows SDK and Python 3.10. Set XRI to the directory containing `openxr/openxr.h`. Run these commands in PowerShell from the repository root.

```powershell
python -m pip install -r requirements.txt pyinstaller
New-Item -ItemType Directory -Force build,vendor
.\source\build_board.bat
.\source\build_frame_probe.bat
.\source\build_game_look.bat
.\source\build_universal_test.bat
.\source\build_check_profiles.bat
.\build\test_universal.exe
python test_direct.py
python build_apps.py
```

Place the original release ZIP in `vendor` without renaming it. Run `python package.py` to verify the original SHA-256 and combine the rebuilt launcher, input helper and rendering module with the OpenXR loader, injection tools, UI modules, backgrounds and third-party licenses from the original package. Output goes to `release`. For `check_registry.py`, supply the Khronos OpenXR registry at `build/xr.xml`.
