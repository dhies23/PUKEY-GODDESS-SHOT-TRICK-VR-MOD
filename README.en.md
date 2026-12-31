> [!WARNING]
> **⚠️ Experimental Pre-release**
> This branch (`prerelease`) and its package are the **experimental 0.7.5.11 build**, for testing and evaluation only. It has not been verified in a live headset session; features may change, revert, or regress at any time. For stable builds, use the official release tied to the `main` branch.

# PukeVR 0.7.5.11 ResourceVR for 《酒鬼女神的酒诡》

[简体中文](README.md) · **English**

[0.6.3 base archive for developers](https://github.com/dhies23/PukeVR/releases/download/v0.6.3/PukeVR-0.6.3-Universal-VR.zip) · [Release notes and SHA-256 checksum](https://github.com/dhies23/PukeVR/releases/tag/v0.6.3)

PukeVR is an unofficial PC VR mod. Install the game separately. Use the locally packaged 0.7.5.11 ResourceVR ZIP. GitHub's automatic source archives are for developers.

## Double Drink in 0.7.5.11

Draw the card and hold one distinct glass in each hand for about 0.1 seconds. You can then release both grips. The game processes both choices in sequence. Normal glass input resumes after the selector closes, so squeezing or lifting again during the transition cannot add another pick.

If the game still lists a submitted glass as available on the same page, the mod verifies the target and can retry that glass once. It skips glasses already taken.

## Dialogue and hand interactions in 0.7.5.10

- When matching rows of in-match dialogue appear at two heights, the clearer copy stays visible. The check compares glyphs, placement and styling. Different text, separate button clips and unavailable source geometry are preserved.
- Point at a card in the left hand, then squeeze the right grip to draw. Moving away cancels a pending draw. To undo a discard, aim at the raised card or its check and squeeze again. Release the grip and pull the right trigger once to submit a complete selection.
- Drawing Double Drink starts glass selection immediately. Hold a different glass in each hand. A shared hint warns when both hands reach for one glass. [See the four glass selection and recovery cues](art/pair.png). After tracking loss, a held grip can only reconnect to the same glass. Release and squeeze again to change targets. Squeezing on an empty ray cannot reserve the next glass.
- Once the doll floats over the rim, you can release it. If the controllers briefly occlude one another, separate your hands and bring them together again. Sustained tracking loss or disappearance of the target cancels the action.
- Release both triggers after a simultaneous pull on the reroll page. Holding right A across a menu no longer repeats confirmation. On Simple, hold Select to catch the coin in flight, then release to open your palm.
- Cinematics can receive input when the VR settings sheet is hidden. Your draft stays available when the sheet returns.

### Changes in 0.7.5.9

- Point at or touch a card in the left hand. Squeeze the right grip while the card is raised. Moving away before gripping clears the target. If left-hand tracking drops, wait for the fan to reappear and squeeze again.
- Selected discards carry a check mark. The right-hand action moves clear of nearby marks. Release the grip and pull the right trigger once when ready. [Preview with 4, 8, 10 and 12 cards selected](art/overflow.png).
- Holding a trigger through the menu no longer sends another confirmation on return. After an OpenXR controller disconnects, release held inputs and center deflected sticks before using them again. The other controller remains usable.

### Changes in 0.7.5.8

- If you grip with both hands during a single-glass choice, release one grip and lift with the hand near the target. Double Drink still needs a different glass in each hand and confirms automatically.
- Discard marks follow the selected cards when the fan changes order. The left hand shows the remaining count. The right hand lights up for confirmation after you finish selecting and release the grip. The table shows just one tilt hint.
- Center the stick to resume grip pickup. Holding the trigger across pickup transitions no longer sends an extra Space press.
- The coin animation hides the original backdrop while preserving the counters. Card descriptions, challenge hints and other text with separate clipping regions stay visible.

## Controller guide and VR settings

[Controller icons](art/prompts.png) · [Quest Touch](art/guides/3.png) · [Valve Index](art/guides/2.png) · [Steam Frame](art/guides/1.png) · [VIVE Wand](art/guides/4.png) · [Windows MR](art/guides/5.png) · [Simple](art/guides/6.png)

**L and R indicate the hand.** The filled circle highlights the face button. Smaller rings show adjacent buttons. On the side view, the upper arrow points to the trigger and the lower arrow points to the grip.

Look to the right of the main menu for the active controller layout. The guide follows Quest Touch, Valve Index, VIVE Wand, Windows MR, Steam Frame and Khronos Simple. The generic OpenXR diagram covers unknown layouts. On Steam 27430232 the launcher temporarily mounts the controller font in the prompts folder. The original in-game widgets draw the menu, confirm, navigation, interaction and movement prompts. The pack is removed on exit. Build 27263398, failed validation or a prompts/disabled file leaves the original game prompts intact. Custom bindings and text embedded in images or video cannot be inferred from the device profile. The VR settings page, controller diagram and palm actions are VR-specific. See the [font license](art/OFL.txt).

Pull the trigger on the side of a palm choice to select it. To check a glass, hold right grip to draw a card, touch the glass with the lighter and pull the right trigger when the rim turns white. Release the grip before ignition to cancel. On Simple, hold right Select to draw the card and press left Select to ignite. Release right Select or press Menu to cancel.

**Open Settings → VR 设置** in the headset. Use the VR button to the right of the settings title. In exploration or a match, open the pause menu first. Use left Menu on Quest Touch, VIVE Wand or Microsoft Motion, Menu on Steam Frame, or `O` or `Esc` on a keyboard. Finish or cancel a held item first. The three original settings tabs keep their own artwork and hit targets.

The VR settings panel stays open and keeps unsaved changes during tab refreshes or controller sleep. A switch to a native tab requires a current hit target to prevent accidental clicks.

Aim and pull the trigger or tap with an extended index finger. Tap a slider to jump to a value or tap its arrows to fine-tune it. Changes preview across both groups. 确定 saves both groups and returns to the previous settings page. 返回 or another main tab discards the draft. 恢复 VR 默认值 resets only VR options and can be undone before saving.

- **视角与转向** controls exploration height (±40 cm), seat height (±24 cm) and seat distance (−12 to +24 cm). Positive values raise the view or move the seat back. Arrows change these offsets by 2 cm. The tabletop and glass targets follow the seated view. Menu scale ranges from 80% to 120%. Face forward and press 立即回正 to immediately re-anchor the menu and seat.
- Horizontal turning can be off, smooth (40–180°/s) or snap (15–90° per flick). Center the stick between snaps. Exploration pitch can be off, normal or inverted. Turn deadzone ranges from 5% to 40%.
- **手柄与显示** covers independent hand/ray and head smoothing, vibration (0–100%), ray width (50–180%), preferred pointer (auto, left or right), analog trigger (35–85%) and analog grip (42–92%) thresholds. A light pull switches the pointer temporarily. The guide and two character switches are independent. Character changes take effect on the next launch.

Settings persist in the `[VR]` section of `vr_settings.ini` beside the launcher. Existing preferences are preserved. Missing keys use defaults.



## Local AI practice mode

Disabled by default. During a match, run `python table_debug.py card 5 --wait 3` in the launcher directory to deal a bell card, or `python table_debug.py tool 3 --wait 3` for the ice pick directly in the right glove. Hold the grip to begin. Requires Python 3.10 or newer. Use `--help` for the ten item names. Practice skips draw and intoxication requirements. It uses the live VR gesture code with private game responses and a fixed practice coin result. The match continues running. Practice actions have no effect on native inventory or scores.

Use `python table_debug.py status` or read `out/table_debug.state` for JSON containing the current nonce, event and both target IDs. The wait flag acknowledges receipt. The final event is `confirmed` or `cancelled`. Use `python table_debug.py reset` to repeat or `python table_debug.py off` to stop. Commands expire after 30 minutes by default.

## Heaven and Hell, tabletop counters and seated play in 0.7.5.11

The active toss belongs to the Heaven and Hell card. The game still handles the opening toss. Use wrist straps and keep hold of your controllers throughout.

1. Select Heaven and Hell in your left hand and hold the right grip. The coin appears in your right hand. Move that hand about 5 cm and keep squeezing for half a second to play the card. Keep holding and touch a glass with the coin.
2. When the glass glows pink and white, raise your hand about 7 cm. This selects the glass and launches the virtual coin. Before the toss, let go of the grip or press right B to cancel. After the card is played, this requests the original Back button when available.
3. Release the grip. Reach for the spinning coin with either hand and squeeze to catch it. Its position stays fixed in tracking space when you turn your head.
4. Release the grip and hold your palm up for half a second. Close your hand or turn it over to interrupt the countdown. Right B lets you retry the catch and keeps the selected glass. The game decides the result. The white skull or red demon appears in your palm for about two seconds. If the native result is unavailable, the mod returns control to the game.

![Offscreen preview of the held coin, toss, catch and reveal](art/coin.png)

During interactive glass selection and card play, the table shows 3D glasses modeled in Blender. The original question marks stay visible. Reach for a glass when the game asks you to choose one.

The counters can appear alongside Status and Back. Point at a card in your left hand to see its description. If you draw a card that retains its printed face, the description moves above the right-hand action hint. It clears when you release the card, turn it into a prop or draw Double Drink.

The Challenge Bonus panel and its help button lie flat on the felt beyond the row of glasses. When the game shows the counters, your balance appears on the left and the level, round and turn appear on the right. Tap a question mark or use a pointer for help. Moving the front panel leaves these counters on the felt. Obscured or overlapping controls keep the native layout.

Recenter while seated and facing forward. At the neutral position your eyes are about 45 cm above the felt. The row of glasses is 52 cm ahead horizontally, with about 64 cm from your eyes to the center of the middle glass. Drawing a card keeps the camera in place. Lean and look down naturally. The right stick can turn horizontally outside navigation. Each headset retains its own eye separation and field of view. We checked the view and tabletop layout in the running game with simulated head and hand poses. Headset validation is still pending.

## Confirming and cancelling an action

[Table.blend](art/Table.blend) contains the [handheld models](art/Blender.png) with game artwork embedded. Ten skill cards use their level-one prints. The two effect card sets have four prints each and stay in card form. Check levels and effects on the original panel. The labels use original brush strokes and digits, plus Chinese system text.

![Offscreen hand interaction preview](art/table.png)

Cards appear on the left hand as they are dealt. During a reroll, point the ray at a bottle to read its name on the chalkboard. The two palm triggers still choose whether to reroll. The VR settings panel now preloads scaled artwork and reuses a single render for both eyes.

![Discard controls, double drink, doll in hand and doll above a glass](art/confirm.png)

[Three views of the doll](art/doll.png), modeled after the rabbit illustration from the scene.

**Palm choices.** Your left hand shows 更改 (Reroll) with its price, and your right shows 就是它了 (Confirm). Pull the trigger on the same side to choose immediately. No aiming, wrist turn or grip squeeze is needed. Pulling both triggers together makes no selection. Release both and try one side again. Rerolling may spend coins. On the card page, pull the right trigger to start a duel when your right hand shows 对决 (Duel). Touching a card hides this button and blocks the duel trigger until you move your hand away.

**Inspect and pick a card.** Touch the top edge of a card or point at it with your right hand to raise it and read its description. Hold the right grip to draw it. Item cards reveal a prop. Ordinary cards keep their print. Drawing Double Drink plays it immediately and frees both hands.

**Check a drink.** Hold the right grip to draw the lighter. Touch a glass with the nozzle. The glass turns pink with a bright white rim. Pull the right trigger once to ignite and commit that glass. You can release the grip after ignition. Pulling the trigger away from a glass has no effect.

**Cancel a pending action** by releasing the grip or pressing right B. After placing the doll, use right B to cancel. The game checks eligibility, including any required intoxication level.

| Item | Action |
|---|---|
| Double drink | Draw the card. Reach for two different glasses and hold one in each hand. Both grips together for about 0.1 seconds confirm the pair. |
| Bell | Shake the bell from side to side once in your hand. |
| Mallet | Wrap your fingers around the handle, aim the striking face down at the rim and move down about 8 cm. |
| Blessing | Lower the doll toward the rim from above. Once it floats you can release the grip. If your hands are already together, separate them first. Bring your hands within 16 cm of each other for a quarter second to confirm. |
| Ice pick or syringe | Move the right hand down about 8 cm above the virtual left palm or wrist respectively. Stop at the pulse. Keep the controllers apart. |
| Reset | Raise the prop about 11 cm, aim forward and pull the trigger. |
| Kiss | Move the card toward your mouth. |
| Discard | The left hand shows how many more cards to remove. Point at a card and squeeze the right grip to select or deselect it. Once enough cards are marked, release the grip and pull the right trigger once to confirm on your right hand. On Simple, point with the right hand, toggle with left Select and confirm with right Select. |

[Grip previews](art/test_grips.png) show how the fingers wrap around the lower mallet handle, the other tools and different glass sizes.

The mallet handle angles forward from the palm, with its striking face down toward the glass. See the [impact demo](art/hammer-demo.mp4) and [grip views](art/grips.png). The lighter and bell stay upright even when the wrist is rolled. The bell opens downward. The ice pick and syringe point down. The pistol barrel follows controller aim. On impact the glass separates into 28 Blender pieces that fall and bounce on the felt before fading. Wine splashes outward and droplets leave wet marks where they land. The glass returns if the game rejects the card. Practice with `python table_debug.py tool 6 --wait 3` and exit with `python table_debug.py off`.

When the pink progress ribbon appears, keep holding the grip for half a second to confirm. You can cancel until it fills. Once submitted, releasing the grip cannot undo an action.

- Reach for a marked glass or aim at it with a white-core beam. Grip, lift 6 cm and hold for half a second. Keep holding until you feel the selection pulse. Dropped items use a common key symbol. If the game offers a second glass, hold the first and use your free hand. Bring the rims together for haptic feedback or tilt toward your mouth to drain the virtual wine. Keep controllers clear of your face. The game owns selection, timing and outcomes. The wine moves when you confirm the lift. The VR view hides the original player drinking overlay. Opponent actions and results follow the game clock.
- Touch and pointer controls remain available for other visible buttons. Restore legacy grip shortcuts by setting `Enabled=0` under `[table]` in `frame.ini` and restarting. Check `[table]` in `log/xr_present.log` and `lift` in `log/pukevr_pad.log` for diagnostics. Offline tests do not verify actual headset reach or game-side recognition.

### Player cut-ins

For Steam 27430232 the launcher mounts a temporary patch covering only ten player skill clips. Five silent chroma-key frames at 24 fps preserve the game media completion event. The helper may request Skip once on a verified skill page that remains active after playing a card. It leaves targets, story, pickups, outcomes and opponent events to the game. Build 27263398 uses only the button fallback. Turning off table controls also turns off this patch and automatic skipping.

## Fan Xun Er’s 3D model and match animations

Version 0.7.5.11 keeps the original character and match animations by default (`fam/disabled`). Enable exploration (探索 3D 女主) and match clips (对局 3D 女主) independently in the launcher or VR settings. Changes take effect on the next game launch. Cards, handheld items and 3D glasses work independently of both options.

For a high five, face her from about 65 cm away and raise your palm to your right near her cheek. Let her raise her glove, then gently meet her palm. Move away to reset. Either controller works.

The exploration switch enables a real-time 3D character with high fives and head pats. The match switch enables 38 Blender-rendered clips on the original video surface, timed by the game's events. These include idle expressions, bowing, suggestions, shuffling, toasting, drinking with a falling liquid level, and selected result and win reactions. Weak results, the opening and unadapted branches retain their original art.

When Fan Xun Er appears in free exploration, approach and touch the top of her hair with either gloved fingertip or palm. No trigger is needed. Keep contact for a smile. Withdraw, then touch again within two seconds for a wink. Try the other hand.

The character requires Steam build 27430232. The base VR mod also supports 27263398. Close the game first. The launcher temporarily mounts the character pack and removes it on normal exit. Uncheck the character option to restore original characters. [Preview and credits](character/README.md). This local package includes model derivatives for private use only.

## Match interaction

If a skill page remains, only the available Back (left) and Skip (right) buttons remain, without the gray panel or drag handle. Tap or aim and pull the trigger about 48 cm ahead and 16 cm below eye level. Each button keeps its position when the other disappears. Pickup dialogs are separate.

The shared ornamental frame is filtered independently of item animation detection, including glass selection with only Back visible. In `log/pukevr.log`, `[frame] ... loaded=1` identifies the texture and `[frame] suppressed=` confirms matching draws were removed.

Story and ending scenes retain the game's frame without an extra gray rim. The picture sits 1.40 m ahead, 1.76 m wide and 7 cm below eye level. Use the launcher's panel recenter command to reposition it. Aim at Skip when the story offers it. Endings without a Skip button retain native controls. See `[skill]` in `log/pukevr.log` and `[story]` in `log/xr_present.log`.

After drawing Double Drink, wait for the grip prompts on both hands. You can grab one glass first, then the other. Release either grip to change that glass before the pair locks. When both hands vibrate together you can let go. No lift, clink or trigger press is needed. See the [double] entries in log/xr_present.log to check the two selection stages.

When the gold or silver key or goddess fragment drops, wait for it to land, aim at the object and pull once per item. For an item information dialog, release the trigger and aim at OK or tap it with your index finger. Display items in ordinary exploration do not activate the pickup beam.

In `log/pukevr.log`, `[selection] kind=1` means glass and `kind=3` means pickup. `component=1` indicates a registered target identified from the cursor hit. `delivered=True` in `log/pukevr_pad.log` means the click was sent, not that the game accepted it.

**Direct card clicks are available only with gestures disabled.** Aim at a card. Pink corners follow its tilt. A short pause (65 ms) requests a preview without playing the card. Press the trigger or right A to confirm, or tap directly with either index finger. The game still decides which cards can be played or discarded. The status page blocks underlying cards.

With gestures enabled your hand appears automatically. Check Hand remains available in legacy mode. Tap Check Status or point and pull a trigger to open it. Point the pink ray at a bottle to read the chalkboard.

With gestures disabled, tap the original on-screen Reroll, Confirm or Duel button, or aim and press the trigger or right A. Release the trigger first after closing a help page. If neither hand is raised, the helper attempts to recover native focus before confirming the intended side once. Release and try again if the page changes or focus cannot be verified. Rerolling can spend in-game coins. See `choice recovery` and `space_sent` in `log/pukevr_pad.log` for diagnostics.

The white bar appears only during matches and card selection. Point at it or reach for it. When it turns pink, hold that trigger to move the panel in three dimensions. Turn your wrist left or right (up to 70 degrees), or tilt it up or down (up to 40 degrees). The panel stays level. Release to place. While dragging, the bar turns wine red with a white stripe and other selections pause. The launcher's recenter command resets position and orientation.

For ordinary glass selection, reach for the glass or aim away from the buttons until the pink ray shows a white core. Grip and lift the glass to select it. The trigger and right A cannot confirm glasses, even with table gestures disabled. On Simple controllers, hold Select to simulate a grip. Triggers still work with menu buttons, pickups and the lighter.

## VR hands

The white gloves end at the wrist. Each open hand measures about 81 mm across the palm and 178 mm from the middle fingertip to the wrist. The rest mesh carries the light and shadow shapes sampled from the original Twohand animation. Five fingers wrap around the mallet handle. See the [open hand](art/tailored.png), [fist](art/grip.png) and [tool grips](art/test_grips.png).

Blender is only needed to rebuild the mesh. The editable [Blender scene](art/Tailcoat.blend) retains its original filename and includes posed hands and a hidden rest mesh. Run art/tailor.py in Blender with hand_paint.py beside it, copy art/tailored_mesh.inc into source, then rebuild the presenter. Gloves.png is the Blender render. The other hand previews use the D3D11 presenter.

## Getting started

Extract the full package into a new writable folder on Windows x64. Connect the headset and controllers, run SteamVR as the OpenXR runtime, then start PukeVR.exe. Run only one version at a time. This build uses the 0.6.5.8 code base and supports Steam builds 27430232 and 27263398.

The game thread reports cup selection, input mode and selection ID. Grip and lift to select a glass. A changed or expired target cancels confirmation. For buttons other than palm choices and hand cards, tap with either index finger and withdraw about 5 cm before pressing again. For distant buttons use the pointer and trigger. Modal pages take priority. Movies and character animations suspend cup selection.

Controller poses drive the hands. Trigger and grip data approximate finger movement when tracking is unavailable. Hands lack scene depth occlusion. Offline tests do not cover a full match in a physical headset.

## Using the right stick

- **Main menu**. The UI starts 1.10 m ahead of your head and is 1.28 m wide by default. This does not move the scene camera. Recenter from the launcher after settling into your seat. Tracked controllers show gloved hands. Aim the pink ray and pull a trigger to click. Alternatively, tilt the right stick to navigate and center it before the next selection. Press right A to confirm or use the right grip if there is no A button.
- **Stereo check**. With both hands in view, each eye should see two gloves and one pointer. The menu combines the background, UI, gloves and pointer in a single stereo projection. Check `log/xr_present.log` for `[menu] hands=3 ray=1 stereo=merged views=2 layers=1` while aiming.
- **Menu detail**. The tracked menu uses a higher resolution stereo target when supported. Check `[menu] sharp per eye` in `log/xr_present.log` for actual dimensions or `[menu] sharp unavailable` for fallback. Gameplay releases this target and keeps its original render size.
- **Free exploration**. Move with the left stick and turn or look up and down with the right stick.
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
| Khronos Simple | Select to click or interact / Menu to go back | Hold right Select to draw, left Select to ignite. No stick movement or turning |

Palm choices, cards and held items take priority over these general bindings. Either trigger interacts using that hand's pointer. In ordinary scenes, A or a trigger sends Space. By default, left grip goes back and right grip sends Enter. Clicking the left or right stick sends Esc or Enter respectively.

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
