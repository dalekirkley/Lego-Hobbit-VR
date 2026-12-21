# PLAYTEST-0: is the mod inside the game? (flat screen, no headset)

**Time:** about 10 minutes. **Headset:** not needed.
**What's being tested:** the mod loads inside LEGO The Hobbit, shows a small marker, and changes nothing else.
**Already checked by Claude:** the mod loads in the real game, in a window and full screen; safe mode works; uninstalling puts every game file back as it was; 39 unit checks and 8 scenarios pass.
**Your saves:** slots 1 and 2 hold your finished games. They are backed up, and this test uses the empty slot 3. Please don't load slots 1 or 2 in this test, because the game autosaves into whichever slot you load.

The mod is already installed.

| # | Do this | You should see | Result |
|---|---|---|---|
| 1 | Open Steam and start **LEGO The Hobbit** as normal. | Logos, then the title screen. No error boxes. | |
| 2 | Look at the **top-left corner** of the screen, in the black bar above the picture. | A small **green square, blinking** between bright and dark green. That is the mod saying "I'm in". | |
| 3 | Watch the title and menu for 30 seconds. | Everything else looks normal: no flicker, no black screen, no odd colours. | |
| 4 | Choose **New Game**, then **Slot 3** (it should already be selected), and play for a few minutes. | The game plays normally and the square stays in the corner. | |
| 5 | Pause the game. | The pause menu looks normal. | |
| 6 | Quit through the game's own menu. | It closes cleanly. | |
| 7 | Anything odd? Stutter, sound, controls? | Nothing unusual. | |

When you're done, say "PLAYTEST-0 done" plus anything that looked wrong.

**If the game won't start:** tell me, and I'll remove the mod. To switch it off yourself, put an empty text file named `lhobvr_safe_mode.txt` in the game folder.

## Results
**First try, 2026-12-20:** the user saw no square. BUG-001, fixed. The log shows a run of about 95 seconds with no errors. Slot 1 was saved during it; a copy from just before is in `backups/saves/2026-12-20_112540_before-playtest-0`.
**Second try, 2026-12-20 (16:06):** passed. The user saw the green square and everything else worked. The log: ACTIVE, the square drawn every frame, no warnings or errors, 60 pictures a second in play. Both real saves are unchanged since the first try.
