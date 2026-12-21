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
