# PLAYTEST-2B: everything brought over from Harry Potter, in the headset

**Time:** about 25 minutes. **Headset:** yes, Steam Frame, seated, controllers on.
**What's being tested:** the 3D picture (PLAYTEST-2) plus everything ported from Harry Potter since then:
- the two views: the game camera (default) and the table-top model ("Free Camera");
- the view-box fade at the edges;
- cutscenes on a flat screen, with hold-A fast-forward;
- the HUD on a panel in the room;
- VR Options, opened from the pause menu or by holding View;
- faster loading screens;
- the quit-crash fix.

**Already checked by Claude without you** (pretend headset):
- All of the above works with pretend head movements: both views, the fade, cutscene screen and fast-forward, the HUD panel, and VR Options from both doors. VR Options rows change and save, and Reset asks before resetting.
- During loading the drawing no longer pauses (the game's 60 fps cap is skipped). In a level, 0 missed headset frames per 10 s.
- 78 unit checks and the stand-in game scenarios pass. Your saves were unchanged after every run.

**Controls:** the Steam Frame controllers act as a gamepad: A, B, X, Y, Menu = Start, View = Back, left stick walks.

> **Comfort: read this first.** Stop at the first sign of feeling **warm, sweaty, or dizzy**. Don't push through it. Take the headset off and wait an hour before trying again. Any nausea is a top-priority bug, so please tell me what you were doing when it started.

**Before you start:**
- SteamVR running, headset on and tracking, controllers on.
- Your saves are backed up (`backups\saves\2026-12-21_102922_manual`).
- The mod is installed (2026-12-21).

| # | Do this | You should see | Result |
|---|---|---|---|
| 1 | Sit down, put the headset on, and start **LEGO The Hobbit** from your Steam library. | A **flat screen** floats in front of you with the logos, then the title. The loading bars move smoothly. | |
| 2 | Press **A** to get past the title. Then **Load Game → slot 3**. Please don't load slots 1 or 2: the game autosaves into the slot you load. | The game responds to the controllers. The level loads. | |
| 3 | Once you control a character, sit still and look straight ahead. If the view isn't in front of you, hold both stick clicks (L3 + R3) for half a second. | The scene in **3D** from the game camera, horizon level, no double image. The recentre puts it in front of you. | |
| 4 | Walk around for a minute and turn your head well past the picture's edges. | The world stays still while your head moves. Past the edges the view **fades out softly**. It shouldn't cut off sharply. | |
| 5 | Look at the hearts and studs. | They're on a **panel in the room**, readable and not painted on your eyes. Tell me if the distance or size feels wrong. | |
| 6 | Press **Menu** (Start) to pause. | The pause menu has a new line, **VR Options**, under Options, in the game's own font. | |
| 7 | Move to **VR Options**, press **A**. Then move to **Free Camera** and press **A**. Press **Menu** to resume. | The rows replace the menu. After resuming you see the world as a **model on a table** in front of you. | |
| 8 | In the table view, hold the **left grip** and move the sticks. Right stick: up/down = height, left/right = turn. Left stick up/down = size. Let go, then walk the character a little. | The table moves, turns and resizes. Your character walks on it. Tell me: tiny toy / about right / too big. | |
| 9 | Hold **View** for 1 second (not paused). In the list, go to **Free Camera**, press **A**, then **B** to close. | A list of VR Options appears in front of you. Free Camera goes Off, and you're back in the game-camera view. B closes the list. | |
| 10 | Play until a **cutscene** starts (any story scene). Watch a little, then **hold A**. | The cutscene plays on a **flat screen**. Holding A runs it about 4 times faster, and letting go returns to normal speed. | |
| 11 | After the cutscene, keep playing for a few minutes, through a door or level change if you can. | Gameplay comes back in your chosen view. Loading looks smooth. Note any stutter, smearing, or anything only one eye sees. | |
| 12 | Comfort check after about 15 minutes of play. | Tell me: fine / slightly off / uncomfortable. | |
| 13 | Quit through the game's menu (Pause → **Quit Game**, then confirm), then take the headset off. | The game closes **without a crash message**, and the headset goes back to SteamVR home. | |

When you're done, say "PLAYTEST-2B done", plus your answers to items 5, 8 and 12 and anything that looked wrong.

**If something goes wrong:** take the headset off first. To quit a game that won't respond, click its window on the PC and press **Alt+F4**. To switch the mod off yourself, put an empty text file named `lhobvr_safe_mode.txt` in the game folder. The game then starts flat, with your own settings back.

## Results
2026-12-21, 11:49–11:52 (about 3½ minutes; the session ended early because of the frame rate).

**What you reported:**
- Bad: very low frame rate in both cutscenes and gameplay. The controllers weren't recognised in the intro. A second, curved screen was visible the whole time, showing the same picture as the VR view.
- Good: the VR menus and options are visible.

**What the logs show:**
- The game managed only 25–44 frames a second; your last real headset run (2026-12-20 20:47) managed 144. The headset side dropped to 24–71 of its 72. Almost all of each frame went into handing the picture over (Present: 20–27 ms, against 4–5 ms before).
- Steam's in-game overlay log says `Starting movie recording at 4408x2480` at 11:49:26. It stopped only briefly, from 11:50:20 to 11:50:25. Steam treated the game as a flat game streamed to the Steam Frame. It copied every full-size (4408×2480) frame to show the game on its own curved screen. That is the second screen, and the copying is what slowed everything. In the Dec 20 runs Steam stopped this within a second (`Clearing capture only gameID`).
- In the intro SteamVR gave the controllers to that flat-game screen, not to the mod (`SteamVR has not given this game input focus`). They began reaching the game once the 3D view was up.
- At 11:52 the picture sharpness (supersampling) was raised from 1.0 to 1.5 in VR Options. Claude set it back to 1.0 so the next test compares like with like.
- Working: the VR Options line in the pause menu opened and closed, cutscene fast-forward switched on and off, and the 3D view and table placement were logged.
- Items 5, 8, 9 and 11–13 were not reached → BUG-009, BUG-010, BUG-011.
