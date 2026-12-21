# PLAYTEST-1: the mod holds the camera, and the game still plays the same (flat screen, no headset)

**Time:** about 15 minutes. **Headset:** not needed.
**What's being tested:** the mod now sits inside the game's camera code. It changes nothing on its own, so the game should look and play exactly as before. This test looks for anything that changed by accident, in places Claude has not reached: cutscenes, character switching and building.
**Already checked by Claude:** in Lake-town, lifting the camera by a test setting moved the view, and setting it back restored it exactly. A marker drawn at the position the mod reads stayed at Bilbo's feet as he walked, and at Gandalf's after a switch. 45 unit checks and 8 scenarios pass. The mod skips its camera hook when that hook is switched off.
**Your saves:** use **New Game → slot 3** again. Please don't load slots 1 or 2, because the game autosaves into whichever slot you load.

The mod is already installed.

| # | Do this | You should see | Result |
|---|---|---|---|
| 1 | In Steam, right-click **LEGO The Hobbit** → Properties → Updates, and set it to **only update when I launch it**. (Answers Q-003: a surprise update could stop the mod working until Claude adjusts it.) | The setting is saved. | |
| 2 | Start **LEGO The Hobbit** from Steam. | The blinking green square in the top-left black bar, as before. | |
| 3 | Choose **New Game → slot 3** and watch the opening cutscene. | It plays normally: the camera moves as the game intends, with no jumps, shaking or odd angles. | |
| 4 | Play for about 5 minutes: walk around, jump, smash things. | The camera follows as usual and the picture looks normal. | |
| 5 | Switch character (the gamepad's top face button, or whichever key you normally use). | The camera moves to the new character, as normal. | |
| 6 | If you reach a pile of bouncing LEGO bricks, build it (hold the build button). | Building looks and plays normally. | |
| 7 | Pause, then quit through the game's own menu. | The menus look normal and the game closes cleanly. | |
| 8 | Anything odd? Stutter, sound, controls, camera? | Nothing unusual. | |

When you're done, say "PLAYTEST-1 done" plus anything that looked wrong.

**If the game won't start or looks wrong:** tell me. To switch the mod off yourself, put an empty text file named `lhobvr_safe_mode.txt` in the game folder.

## Results
**2026-12-20 (17:37-17:42):** passed. The user: everything worked, but the motion was a little uneven ("frame pacing a little off"). BUG-003.
The log: ACTIVE, no warnings or errors. The game started with vsync off and drew about 72 pictures a second on the 60 Hz screen. At 17:40 the game turned vsync on (a steady 60), and at 17:41:50 off again. The Stage 0 logs show the same start, so Stage 1 did not cause it. Q-003 (Steam updates) set by the user in item 1.
