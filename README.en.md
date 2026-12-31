# PukeVR 0.7.5.1 ResourceVR for 《酒鬼女神的酒诡》

[简体中文](README.md) · **English**

[0.6.3 base archive for developers](https://github.com/dhies23/PukeVR/releases/download/v0.6.3/PukeVR-0.6.3-Universal-VR.zip) · [Release notes and SHA-256 checksum](https://github.com/dhies23/PukeVR/releases/tag/v0.6.3)

PukeVR is an unofficial PC VR mod. Install the game separately. Use the locally packaged 0.7.5.1 ResourceVR ZIP. GitHub's automatic source archives are for developers.

## Match interaction

During item use, only the available Back (left) and Skip (right) buttons remain, without the gray panel or drag handle. Tap or aim and pull the trigger about 48 cm ahead and 16 cm below eye level. Each button keeps its position when the other disappears. Pickup dialogs are separate.

The shared ornamental frame is filtered independently of item animation detection, including glass selection with only Back visible. In `log/pukevr.log`, `[frame] ... loaded=1` identifies the texture and `[frame] suppressed=` confirms matching draws were removed.

Story and ending scenes retain the game's frame without an extra gray rim. The picture sits 1.40 m ahead, 1.76 m wide and 7 cm below eye level. Use the launcher's panel recenter command to reposition it. Aim at Skip when the story offers it. Endings without a Skip button retain native controls. See `[skill]` in `log/pukevr.log` and `[story]` in `log/xr_present.log`.

For a two-glass selection, release the trigger after the first glass. Aim at another available glass, wait for the white core of the pink beam and pull again. Holding the trigger does not confirm the next target.

When the gold or silver key or goddess fragment drops, wait for it to land, aim at the object and pull once per item. For an item information dialog, release the trigger and aim at OK or tap it with your index finger. Display items in ordinary exploration do not activate the pickup beam.

In `log/pukevr.log`, `[selection] kind=1` means glass and `kind=3` means pickup. `component=1` indicates a registered target identified from the cursor hit. `delivered=True` in `log/pukevr_pad.log` means the click was sent, not that the game accepted it.

Aim at a card. Pink corners follow its tilt. A short pause (65 ms) requests a preview without playing the card. Press the trigger or right A to confirm, or tap directly with either index finger. Duel and Check Status also accept touch and pointer input. The game still decides which cards can be played or discarded. The status page blocks underlying cards.

Tap Check Hand or Check Status, or aim and pull a trigger. Availability depends on the game phase and cards held. In Check Status, move the pink ray away from Back and point at a bottle to see its details. No click is needed. A light pull on the other trigger switches hands. After stick input, center it for about 0.6 seconds. Use Back to leave and release the trigger before selecting a glass.

After closing coin or question-mark help, release the trigger. Touch either hand-shaped choice with your index finger or aim and press the trigger or right A. No manual stick step is needed. If neither hand is raised, the helper attempts to recover native focus before confirming the intended side once. Release and try again if the page changes or focus cannot be verified. Rerolling can spend in-game coins. See `choice recovery` and `space_sent` in `log/pukevr_pad.log` for diagnostics.

The white bar appears only during matches and card selection. Point at it or reach for it. When it turns pink, hold that trigger to move the panel in three dimensions. Turn your wrist left or right (up to 70 degrees), or tilt it up or down (up to 40 degrees). The panel stays level. Release to place. While dragging, the bar turns wine red with a white stripe and other selections pause. The launcher's recenter command resets position and orientation.

Aim away from panel buttons to select glasses. A fresh game-reported hit adds a white core to the pink ray and lights up a larger diamond. The tip indicates status, not the depth or color of the glass itself. Pull the trigger or press right A to confirm. Lightly squeeze the other trigger to switch hands. After stick navigation, center the stick and wait about 0.6 seconds before lightly squeezing to resume pointer selection.

## Tailored hands

The art folder contains the Blender render Gloves.png, the D3D11 test renders tailored.png and grip.png, and the editable Tailcoat.blend. Run tailor.py in Blender to regenerate the scene and mesh. Place the new tailored_mesh.inc in source before rebuilding.

Includes ResourceVR 0.7.1 interaction fixes. The renderer embeds the Blender mesh and draws the gloves, cuffs and buttons for each eye with ink outlines, creases and two-tone shading. Playing requires no Blender installation.

## Getting started

Extract the full package into a new writable folder on Windows x64. Connect the headset and controllers, run SteamVR as the OpenXR runtime, then start PukeVR.exe. Run only one version at a time. This build uses the 0.6.5.8 code base and supports Steam builds 27430232 and 27263398.

The game thread reports cup selection, input mode and selection ID. Pulling the trigger keeps the pointing origin stable. A changed or expired target cancels confirmation. Touch recognized buttons with either index finger and withdraw about 5 cm before pressing again. For distant buttons use the pointer and trigger. Modal pages take priority. Movies and character animations suspend cup selection.

Controller poses drive the hands. Trigger and grip data approximate finger movement when tracking is unavailable. Hands lack scene depth occlusion. Offline tests do not cover a full match in a physical headset.

## Using the right stick

- **Main menu**. The UI starts 1.10 m ahead of your head and is 1.28 m wide. This does not move the scene camera. Recenter from the launcher after settling into your seat. Tracked controllers show gloved hands. Aim the pink ray and pull a trigger to click. Alternatively, tilt the right stick to navigate and center it before the next selection. Press right A to confirm or use the right grip if there is no A button.
- **Stereo check**. With both hands in view, each eye should see two gloves and one pointer. The menu combines the background, UI, gloves and pointer in a single stereo projection. Check `log/xr_present.log` for `[menu] hands=3 ray=1 stereo=merged views=2 layers=1` while aiming.
- **Menu detail**. The tracked menu uses a higher resolution stereo target when supported. Check `[menu] sharp per eye` in `log/xr_present.log` for actual dimensions or `[menu] sharp unavailable` for fallback. Gameplay releases this target and keeps its original render size.
- **In game**. Move with the left stick and turn or look up and down with the right stick.
- **Cup selection**. The right stick navigates when the foreground game shows the system cursor or the helper detects cup selection. Center the stick after leaving selection to resume looking around. No modifier is required.
- **If detection fails**. Custom menus with a hidden cursor may go undetected depending on the game version. Use the keyboard arrow keys or create an empty file named `right_stick_nav` beside the launcher to force navigation. This disables right-stick camera control until you remove the file.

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

## Building and testing

Use Windows x64, VS 2022 C++ Build Tools, Windows SDK and Python 3.10. Set XRI to the directory containing `openxr/openxr.h`. Run these commands in PowerShell from the repository root.

```powershell
python -m pip install -r requirements.txt pyinstaller
New-Item -ItemType Directory -Force build,vendor
python verify.py
```

Place the original release ZIP in `vendor` without renaming it. Run `python package.py` to verify the original SHA-256 and combine the rebuilt launcher, input helper and rendering module with the OpenXR loader, injection tools, UI modules, backgrounds and third-party licenses from the original package. Output goes to `release`. For `check_registry.py`, supply the Khronos OpenXR registry at `build/xr.xml`.
