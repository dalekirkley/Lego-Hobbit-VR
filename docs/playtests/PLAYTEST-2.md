# PLAYTEST-2: first look in the headset (3D from the game camera)

**Time:** about 20 minutes. **Headset:** yes, Steam Frame, seated.
**What's being tested:** the game now goes to your headset in 3D. In logos, menus and loading you see a flat screen floating in front of you. Once there is a game scene, you see it in 3D from where the game camera is, and you can look around with your head. The horizon stays level even when the game camera tilts. Your **Steam Frame controllers work as a gamepad**: the labelled buttons do what they say (A, B, X, Y, Menu = Start, View = Back), the left stick walks. This is Harry Potter's finished controller code, brought forward after the second try. A real gamepad works too.

**Already checked by Claude without you** (a "pretend headset" run in the Erebor hub):
- The game draws 144 pictures a second: one per eye, 72 for each, the Steam Frame's rate. Hardly any headset frames are missed.
- The two eyes are 64 mm apart, and the game draws with the headset's wider lens.
- The picture fills the whole frame (3936x2216, no black bars).
- Turning the pretend head turns the view, and the world is drawn in the new direction too.
- The game keeps drawing when its window isn't in front.
- 58 unit checks and the 11 stand-in game scenarios pass, and your saves were unchanged after every run.

**Known limits, not bugs:**
- The HUD (minimap, hearts, studs) and menus shown over a game scene (pause, "Confirm Load?") are flat and look far away. They move to a panel and a screen in later stages (BUG-004).
- Cutscenes play in 3D from the game's own camera, so a camera cut moves you at once. If that feels bad, look away or close your eyes until it ends.
- On the PC monitor the picture looks stretched sideways. That's normal: it's shaped for the headset.

> **Comfort: read this first.** Stop at the first sign of feeling **warm, sweaty, or dizzy**. Don't push through it. Take the headset off and wait an hour before trying again. Any nausea is a top-priority bug, so please tell me what you were doing when it started.

**Before you start:**
- SteamVR running, headset on and tracking, gamepad or controllers on.
- Your saves are backed up (`backups\saves\2026-12-20_191046_pre-playtest2`).
- The mod is installed.
- While VR is on, the mod changes four things in the game's own settings: the picture size, the game's drawing thread, motion blur and depth of field. Your own values are kept, and come back when the mod is switched off or uninstalled.

| # | Do this | You should see | Result |
|---|---|---|---|
| 1 | Sit down, put the headset on, and start **LEGO The Hobbit** from your Steam library (in the headset, or click it on the PC first). | After a few seconds a **flat screen** floats in front of you with the logos and then the title. | |
| 2 | Press **A** on the right Steam Frame controller. | The game responds (skips the logo or moves on). If nothing happens, tell me; the log says why. | |
| 3 | **Load Game → slot 3** (the save from PLAYTEST-1). Please don't load slots 1 or 2: the game autosaves into whichever slot you load. | The loading screens show on the flat screen or in 3D. Either is fine; note which. | |
| 4 | Once you control a character, sit still and look straight ahead. | The scene in **3D**, seen from just behind the character like the normal game view, horizon level. Both eyes agree: no double image. | |
| 5 | Slowly lean left, right, forward and back, and turn your head. | The world **stays still** while your head moves in it, 1:1 with your head. | |
| 6 | If "straight ahead" isn't where the game view is, press both sticks in (L3 + R3) and hold for half a second. | The game view jumps to sit in front of you. | |
| 7 | Walk the character around for a minute. | The view travels with the game camera as it follows the character. Note anything that feels uncomfortable, such as turns or speed. | |
| 8 | How big does the world look? | Tell me: tiny toy / about right / too big. | |
| 9 | Look at shadows, glows, fire, water and shiny floors. Close one eye, then the other. | Each looks the **same in both eyes**: nothing only one eye sees, nothing smeared or doubled. | |
| 10 | Turn your head quickly left and right a few times. | Note any judder, black edges, or a world that lags behind your head. | |
| 11 | Look at the HUD (minimap, studs) and pause the game (Start), then resume. | Flat and far away, as expected (known limit). Tell me only if it hurts your eyes. | |
| 12 | If a cutscene plays, watch a little of it. | Plays in 3D. Tell me how the camera cuts felt (fine / unpleasant). | |
| 13 | Comfort check after about 10 minutes of play. | Tell me: fine / slightly off / uncomfortable. | |
| 14 | Quit through the game's menu, then take the headset off. | The game closes, and the headset goes back to SteamVR home. | |

When you're done, say "PLAYTEST-2 done", plus your answers to items 8, 12 and 13 and anything that looked wrong.

**If something goes wrong:** take the headset off first. To quit a game that won't respond, click its window on the PC and press **Alt+F4**. To switch the mod off yourself, put an empty text file named `lhobvr_safe_mode.txt` in the game folder. The game then starts flat, with your own settings back.

## Results
**2026-12-20, first try (19:54-19:59):** stopped at item 2. The picture reached the headset in 3D, but neither the gamepad nor the controllers worked, and there was no game window to click, so the game had to be force-quit. Cause: the game window was hidden (BUG-005, sev-1). Fixed: the window now shows on the monitor and comes to the front. Try again from item 1.
**2026-12-20, second try (20:27-20:30):** the game window was in front the whole time (BUG-005 fix worked), but the Steam Frame controllers did nothing, and the game was force-quit. Cause: while the headset program runs, SteamVR gives the controllers to it, not to the game as a gamepad; passing them on is Harry Potter's Stage 3 code, which hadn't been brought over (BUG-007). Fixed by porting it now. Try again from item 1.
**2026-12-20, controller check (20:47-20:53):** the controllers work (user: "controllers work"; 617 input changes in the log). Quitting ended in a crash (BUG-008), fixed for the next session.
