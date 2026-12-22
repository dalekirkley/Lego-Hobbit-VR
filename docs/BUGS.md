# Bug log

Severity: 1 = crash, hard lock or nausea; 2 = feature broken; 3 = wrong with a workaround; 4 = polish or speed note.
A bug stays open until a playtest verifies the fix. State a hypothesis before fixing; after three failed fixes, stop and ask for a fresh capture.

Format: `### BUG-NNN: title`, then Status, Severity, Stage, Reported, Repro, Expected, Actual, Evidence, Hypothesis, Fix, Verified.

### BUG-001: the marker square is invisible
Status: verified (PLAYTEST-0, second try, 2026-12-20) | Severity: 2 | Stage: 0 | Reported: PLAYTEST-0, first try, 2026-12-20
Repro: start the game with default settings. Expected: blinking green square, top left. Actual: none.
Evidence: the log counted every square as drawn (`markers=509`), but a picture taken after drawing showed none.
Cause: the square was drawn with Direct3D's Clear, which is cut off by the game's viewport (letterbox) and scissor. The stand-in game had neither, and Claude had not looked at the square in the real game.
First fix: open the viewport. Not enough: still invisible in the real game. A scissor in the stand-in game hid it in the same way.
Fix: fill the finished picture directly (ColorFill). Seen in pictures from the real game, full screen: logos, title, gameplay, both blink colours.
Lesson: "the call succeeded" is not "it can be seen". The stand-in game now has a letterbox and a scissor, and `tools/shot.ps1 -Marked` takes the picture as the player sees it.

### BUG-002: the test tools' save check compared nothing
Status: fixed | Severity: 3 | Stage: 0 | Reported: Claude, 2026-12-20
The check listed no files, so it always said "unchanged". Copies made before and after those test runs are identical, so no harm was done. It now stops with an error when it finds no saves, and says how many it compared.

## Watch list: what cost time in Harry Potter
- Markers and HUD pieces at a different depth in each eye.
- Cutscene detection slow or wrong in either direction.
- The game pausing when another window takes the front.
- Blur effects using the other eye's camera from the frame before.
- Uneven game time between the two eyes' frames (caused a crash and ghosting).
- Moving pictures inside the world changing with the head.
- Loading stutter from texture uploads and a hidden 60 fps cap.
- Settings left changed after uninstalling.

### BUG-003: uneven motion on the flat screen
Status: closed: not a mod bug (SteamVR in the background) | Severity: 3 | Stage: 1 | Reported: PLAYTEST-1, 2026-12-20
Repro: start the game on a 60 Hz screen with its own vsync setting on (`VerticalSync 1`).
Evidence: the log shows the device created with vsync off (`interval=0x80000000`) and about 72 pictures a second (13.9 ms each), not 60. At 17:40 the game reset to vsync on (steady 16.7 ms), and at 17:41:50 back to off. The Stage 0 logs (11:33, 16:06) start the same way.
Cause: the game's own start-up, not the mod. 72 pictures on 60 screen refreshes means some pictures are shown twice and some never: uneven motion (and tearing).
Fix: new setting `render.flat_vsync` (default "on") keeps vsync on whenever the game asks for it off; "game" leaves the game's choice. `render.no_vsync` still wins for speed tests and VR. Three new stand-in game checks pass. Not yet checked in the real game: SteamVR was running, so Claude did not start the game.
Update, 2026-12-20: the user says they switched the game's own vsync option during PLAYTEST-1 (the two Resets in the log), and the unevenness was the same either way. So vsync is not the cause, and `render.flat_vsync` (kept: harmless, gives one picture per refresh) does not fix this.
Numbers from that run: vsync on, p50 16.67 ms but p99 about 20.5 ms; vsync off, p50 13.9 ms, p99 about 19.5 ms (PLAYTEST-0's 72 fps part: p99 16.1-17.2 ms). SteamVR was running during both playtests.
Next hypotheses, to test by Claude's own runs: H2 the mod's per-frame work (Stage 1 added a back-buffer query, viewport and camera hooks); H3 SteamVR sharing the graphics card; H4 the game itself. The speed line now also logs the mod's own time per frame and a count of uneven frames (more than 3 ms off the usual).
Claude's runs, 2026-12-20 18:10-18:40, SteamVR closed, 1920x1080 full screen, 16:9, the same fixed walk in Dale each time:
- The mod's own work: 0.015 ms a frame on average, 0.5 ms at most. H2 ruled out. Camera hook and marker off: the same pattern (24 against 71 late frames on the walk; noise between runs).
- No frame ever missed a screen refresh (longest about 22 ms at 60 Hz).
- New measurement (`motion:` line): the camera moved on every picture while walking, with no stalls and no double steps, with the render thread on and off. The character's own steps showed only a few stalls where it stops and starts.
- So, without SteamVR, Claude's runs show even motion. H3 is now the lead: in both of the user's playtests SteamVR was running (started 17:36:41, a minute before the game), and the game was held to about 72 pictures a second, the headset's rate. Without SteamVR it runs at 420+ with vsync off. Something tied to SteamVR was setting the pace.
Next: the user plays once with SteamVR closed. If it is smooth, the cause is SteamVR in the background (outside the mod; Stage 2 replaces flat pacing anyway). If not, Claude needs a short description of what looks uneven (the whole picture, only the character, or only when turning).
Result, 2026-12-20 18:33: the user reports "Smooth now" with SteamVR closed. No new game log after Claude's runs (last 18:26), so this is most likely the user watching Claude's automated runs on the monitor: same build, SteamVR closed. Cause: SteamVR running in the background held the game to its 72 Hz pace while the monitor ran at 60 Hz. Not the mod. Advice for flat play: close SteamVR first. Stage 2 replaces flat pacing with the headset's.


### BUG-004: HUD, menus over the scene and cutscene cuts in 3D (known limit)
Status: open (later stages) | Severity: 3 | Stage: 2 | Reported: Claude, pretend-headset run, 2026-12-20
What: in 3D the HUD (minimap, hearts, studs) and menus drawn over a 3D scene (for example "Confirm Load?") are drawn flat at the same spot in both eyes, so they seem very far away and may be hard to focus on. Cutscenes are shown in 3D from their own camera, so a camera cut moves your viewpoint at once.
Plan: Harry Potter's answers - HUD on a floating panel (Stage 8 here), cutscenes and in-scene menus on the flat screen (cutscene stage). Comfort risk to watch in PLAYTEST-2: look away from a cutscene if a cut feels bad.

### BUG-005: in VR the game ignores the gamepad and its window can't be found
Status: fixed, waiting for PLAYTEST-2 | Severity: 1 (hard lock: the game had to be force-quit) | Stage: 2 | Reported: PLAYTEST-2, 2026-12-20
Repro: start the game with VR on. The picture reaches the headset, but neither the gamepad nor the Steam Frame controllers do anything, and there is no game window on the desktop to click.
Evidence: the game's window (class TTalesWindow) exists but is hidden (no WS_VISIBLE), so the process has no main window. Claude's pretend-headset runs showed the same (`focus_game.ps1`: "game window not found"); its own button presses reached the game anyway because they go through the mod's test input, not through Windows.
Cause: the game believes it runs full screen, where Direct3D shows its window. The mod switches the device to a window for the headset picture, so nothing shows it. A hidden window never comes to the front, so Steam Input (gamepad, controllers as a gamepad) and the keyboard never reach the game.
Fix: new setting `vr.show_game_window` (default on). When the mod switches the game to a window, it shows the window, fits it on its monitor at the picture's shape (the headset picture stays full size) and brings it to the front. The log now says when the game window gains or loses the front. Checked by Claude: the window shows and comes to the front; real Enter key presses moved the title screen to the main menu. 58 unit checks and the 11 stand-in game checks pass.

### BUG-006: one camera from another thread when a scene starts (watch)
Status: open (watch) | Severity: 4 | Stage: 2 | Reported: Claude, 2026-12-20
What: the check added in Stage 2 fired once at the start of a scene (the opening fly-through, 20:05:35, and once in PLAYTEST-2 at 19:58:43): one camera was built on a thread other than the one that draws. Every other frame came from the drawing thread.
Likely cause: a loading thread builds one camera before the first frame of a scene; harmless if it is only ever one frame. Watch for: doubled or swapped eyes for an instant when a scene starts.

### BUG-007: Steam Frame controllers do nothing in VR
Status: fixed, waiting for PLAYTEST-2 | Severity: 1 (no way to play; the game had to be force-quit) | Stage: 2 | Reported: PLAYTEST-2 second try, 2026-12-20
Evidence: the game window was in front all the time (BUG-005 fix worked); no controller input reached the game. The error lines at 20:30:46 came from the user's force quit, not a crash.
Cause: with the headset program running, SteamVR gives the controllers to it (OpenXR), not to the game as a gamepad. The headset program already reads them; the game side that turns them into a gamepad was Harry Potter's Stage 3 and had not been ported. PLAYTEST-2 wrongly said the controllers would act as a gamepad.
Fix: ported Harry Potter's controller layer (D-013): `input/vr_gamepad.h` (Steam Frame layout, left-handed default, menu mode, rumble) and the merge in `xinput_hook` (gamepad + controllers + test scripts on pad 0), L3+R3 recentre, the grips+triggers hand swap and the input log. Settings `input.vr_controllers`, `input.dominant_hand`, `input.left_stick_walks`, `input.swap_hands_combo`, `input.vr_rumble`, `input.menu_either_hand`, `diagnostics.input_log`. 20 controller unit checks from Harry Potter pass. Not checkable without the headset.

### BUG-008: crash when quitting the game in VR
Status: fixed, not yet installed (SteamVR was running) - check at the next headset session | Severity: 2 (the game is closing anyway, but it ends in a crash) | Stage: 2 | Reported: controller check, 2026-12-20
Evidence: twice the same access violation at LEGOHobbit.exe+29459B (reading FFFFFFFF) right after the game asked for a new picture size (3175x1786 on the second try, 3840x2160 on the controller check, right after A on the quit choice). The mod let the game change size under the shared eye pictures.
Fix: in VR the picture stays the headset's size; the same-size Reset is then skipped on the D3D9Ex device, as at every other Reset.
Also seen: the headset program enables the Steam Frame controller profile, but SteamVR bound the Touch/Index profiles, so the mod used its generic layout (works; the labelled-button layout of Harry Potter's D-014 is not active). Watch.

### BUG-009: very low frame rate in the headset (PLAYTEST-2B)
Status: cause confirmed (PLAYTEST-2C, started from the PC: 72-180 fps, Steam grabbed only a 100x30 picture); same workaround as BUG-010 | Severity: 1 (the playtest had to stop) | Stage: 2 | Reported: PLAYTEST-2B, 2026-12-21
What: 25–44 game frames a second (it was 144 on 2026-12-20) in menus, cutscenes and play. The headset side fell to 24–71 of 72. Present took 20–27 ms (it was 4–5).
Evidence: lhobvr.log 11:49–11:52; Steam `logs/gameoverlay_renderer.7.txt`: "Starting movie recording at 4408x2480" at 11:49:26 (stopped only 11:50:20–25); `streaming_log.txt`: "Streamed game has created a window", capture not cleared (on 2026-12-20 20:47 it was cleared within 1 s).
Hypothesis: Steam streamed the game to the Steam Frame as a flat game and copied every 4408×2480 frame for it. The game was probably started from the headset's Steam library this time, which sent a "ShowGame" request (vrserver 11:49:08). The new Harry Potter features are probably not the cause: the overlay grabbed frames from the very first frame, before any of them was active.
Check: start the game from Steam on the PC, then put the headset on (PLAYTEST-2C). If the frame rate is back and the curved screen is gone, the mod fix is to stop Steam from grabbing the frames whatever way the game is started.

### BUG-010: a second, curved screen shows the game the whole time
Status: reopened (PLAYTEST-2D: back, worse; game force-quit) | Severity: 1
Update 2026-12-21 13:00: the PC-start workaround was a coincidence. What actually matters is whether SteamVR is already running when the game starts. In PLAYTEST-2B (SteamVR since 11:49:01, game 11:49:12) and PLAYTEST-2D (SteamVR 12:56:24, game 12:56:51), Steam's headset link asked to "ShowGame" and Steam copied every frame: 4408x2480 then 6608x3720 at supersampling 1.5. In PLAYTEST-2C, SteamVR started together with the game (12:16:27) and nothing was copied. This matches Steam's per-game option "Use Desktop Game Theatre while SteamVR is active". Fix tried: you turned off Steam's Desktop Game Theatre (a global Steam setting, not per game as Claude first said).
Update 2026-12-21 13:10 (third try, no fix → stall report): with the theatre off, Steam still copied every 6608x3720 frame from 13:08:03 to 13:08:21, and those were exactly the slow seconds (22-32 fps). After the copying stopped: 79 fps. The headset still sent "ShowGame/ShowOverlay" (13:06:36, 13:08:21).
Tried so far: (1) start from the PC: worked once, by chance; (2) Desktop Game Theatre off: no change.
What the evidence says: the copying is done inside the game by Steam's overlay (gameoverlayrenderer.dll, "Starting movie recording at <picture size>") whenever the Steam Frame asks to show the running game. It costs time in every frame because the picture is very large (4408x2480, or 6608x3720 at supersampling 1.5).
Next experiment (lowest risk, reversible): switch the Steam overlay off for The Hobbit only (Steam → the game's Properties → General → "Enable the Steam Overlay while in-game"). Without the overlay inside the game, the frame copy can't happen. If that fixes it, the mod-side follow-up is to keep the game's picture away from Steam's copy whatever the settings.
Result (13:11, fourth try): no change. The overlay setting only hides Steam's menu; the overlay was still loaded and copied 6608x3720 frames (17-20 fps, Present 40-52 ms).
New lead: Steam logged "Streamed game has created a window" at 13:11:38.402, 0.24 s after the mod made the game window visible (vr.show_game_window, the BUG-005 fix, 13:11:38.162). Harry Potter keeps the window hidden and never had this. The controllers no longer need the window (BUG-007: they come through SteamVR).
Experiment 5: vr.show_game_window = false, set in the player's lhobvr.ini (2026-12-21 13:15). The default isn't changed until the headset shows it works.
Result (13:14-13:17): Steam copied no frames at all, and you reported "performance is better overall". Fix: vr.show_game_window now defaults to off (installed 2026-12-21 13:25). Waiting for one more headset check before closing. | Stage: 2 | Reported: PLAYTEST-2B, 2026-12-21
What: next to the 3D view, a curved flat screen shows the same game picture throughout, including during play.
Hypothesis: same cause as BUG-009. This is Steam's own screen for a flat game streamed to the Steam Frame, not something the mod draws: the mod sends only flat panels, never a curved one.

### BUG-011: controllers don't work in the intro
Status: likely not a mod bug (PLAYTEST-2C: presses reached the game at 12:17:27-41; the game itself stops reading the controller in the opening intro, 12:17:22-47, and the mod's hold-A fast-forward leaves that part out on purpose, carried over from Harry Potter). You decided 2026-12-21: leave the intro as it is (no fast-forward) | Status: closed, by your decision | Severity: 3 | Stage: 2 | Reported: PLAYTEST-2B, 2026-12-21
What: the controllers did nothing during the intro screens. They worked later in 3D.
Evidence: lhobvr.log 11:49:27: "VR controllers not reaching the game (SteamVR has not given this game input focus...)"; host log: no controller profile at 19:49:27 UTC.
Hypothesis: same cause as BUG-009. Steam's flat-game screen held the controllers until the 3D view took over.
Reopened 2026-12-21 (you): "game intro still cannot be sped up with A, whereas the main menu screen can, Very much the wrong way around." The game ignores the controller in the intro, and the intro is timed by its sound, so speeding up the game clock alone could not work. Fix (cutscene.fast_forward_intro, default on): holding A fast-forwards the intro too, and fast-forward now also moves the sound position the game reads (sound itself plays normally). Pretend-headset test, A held from 12 s: intro to the title area in 29 s (45 s without). Installed 16:42.

### BUG-012: judder and split-second drops to the flat screen in play
Status: fix built and installed 2026-12-21 (table.cutscene_settle_s); pretend-headset run: 0 false cutscenes in 2 min; waiting for PLAYTEST-2D | Severity: 2 | Stage: 2 | Reported: PLAYTEST-2C, 2026-12-21
What: "lots of frame rate judder, and dropping back to flat screen".
Evidence: lhobvr.log 12:18-12:21: 481 switches cutscene ↔ play; 468 of them lasted under 50 ms (mostly at 35 or 24 camera records, which are gameplay). The headset got only 208-717 of the 720 3D pictures per 10 s; the rest went to the flat screen.
Cause: the cutscene test (camera_hook::InCutscene: black bars, or no character with 20-26 camera records) flickers in some gameplay. At 35 records only the black-bar test can fire, so some gameplay pass sets a full-width, shorter viewport for a frame.
Update (PLAYTEST-2D retry, 13:17): flicks remained. The new log line showed full-width viewports anchored to the bottom of the picture with a changing height (6608x2200 at y=1520, 6608x3432 at y=288, ...), mistaken for cutscene bars. Fix 2: bars only count when they're centred (equal top and bottom, within 8 px). Installed 13:25.
Fix: the cutscene answer only changes once the raw test has held for 0.25 s (table.cutscene_settle_s, 0 = off). Each change now logs why (black bars and their size, front end, camera records), so any remaining false cutscene can be traced. Cost: real cutscenes switch to the flat screen 0.25 s later.

### BUG-013: judder at supersampling 1.5
Status: cause found, workaround set (supersampling back to 1.0 in your settings) | Severity: 2 | Stage: 2 | Reported: PLAYTEST-2D retry, 2026-12-21
What: frame pacing drops in play, the intro and cutscenes.
Evidence: at supersampling 1.5 (6608x3720 per eye, chosen in VR Options), the headset program's copy of each eye spiked to 3-23 ms (usually 0.1 ms) and it reused 10-30 of every 300 headset frames; the game delivered only 487-560 of 720 pairs per 10 s. At 1.0 (PLAYTEST-2C): copy spikes under 1 ms, 0-3 reused. The game itself keeps up even at 1.5 (pretend headset, 13:20: 144 fps, GPU 2.3 ms per frame, 720 of 720 pairs), so the bottleneck is handing the big picture to SteamVR.
Correction (you, 2026-12-21: "it's not the GPU"; fpsVR shows the graphics card barely loaded at 1.5): agreed. The host's "copy" timer measures time on the processor: it is time spent *waiting*, not graphics work. Inside that step, one part could wait for the graphics card's queue: the frame-stamp check (patch 0010, a diagnostic) read back a pixel with a blocking read.
Fix 1 (host patch 0013): that read never waits now; if the pixel isn't ready it is skipped and counted (stamp_skipped). The host log now also shows the worst time of each part of the copy step: copy_parts_max_us = open/copy/stamp/flush. Supersampling set back to 1.5 for the retest, so the next run shows which part waits.
Result (13:34 run, you: "that didn't fix it"): the hand-over now waits only in the driver flush, and those waits don't line up with the repeated frames. The game's own log does: each late pair had one eye taking 14-18 ms, of which up to 12.4 ms was the game locking its 3D model buffers. The game reads those buffers back ~2,300 times a second. In the stock game they keep a copy in memory, so reading is free; on the mod's Ex device they live only on the graphics card, so each read waited for the card to finish with that buffer. The card isn't busy, but bigger pictures mean longer waits - which is why 1.5 is worse than 1.0.
Test (D-020), you: "juddering seems confined to when moving, but also in the intro and cutscenes"; fpsVR shows CPU spikes. Head-only movement is smooth, so the headset side is fine (SteamVR fills repeated frames for head turns, but can't for things moving in the game). The CPU spikes match the headset program's 8-33 ms waits inside the driver and SteamVR.
Hypothesis 4: game time per picture isn't matched to the headset. The even clock steps each frame by a running average of real frame times (steps 4.5-9.4 ms where 6.94 is right), so things in the game move by uneven amounts from one shown picture to the next - visible whenever the camera or characters move, never when only your head does.
Result of fix 4 (14:34 run), you: "about the same". SteamVR's own count for the session: 7,725 pictures shown, 0 dropped, 0 reprojected - SteamVR showed every frame on time. The headset program re-showed an old pair 0-19 times per 300 (was 23-30 before fix 2). So frame drops are now small; the judder you still see while things move probably isn't missing frames.
New hypothesis (5): the two eyes show the game ~7 ms apart (BUG-014). In a camera that follows the character, fix BUG-014 made the world agree between the eyes but moved the 7 ms difference onto the character, which you watch all the time. Things in motion seen by each eye at a different moment read as shimmer/judder and wrong depth (Harry Potter's watch list: "uneven game time between the two eyes' frames ... ghosting"). Test asked: switch "Both eyes from the same moment" off and on while walking.
Fix 4 (vr.headset_clock, default on): each game frame steps by exactly the time between the headset moments its picture is shown (from the headset's own predicted display times; the right eye half a headset frame after the left). When the headset skips a frame, game time skips with it, so motion stays true. Pretend headset at 1.5 (14:29): game steps 6.88-7.07 ms (before 4.5-9.4), all 1,440 frames timed by the headset, 720 of 720 pairs, 0 missed; saves unchanged. Installed 14:31.
Result of fix 2 (13:53 run): you, "not gone". Game side fixed (0 missed headset frames); what remains is on the headset side or in the game camera's own movement - see stall report D-020.
Fix 2 (render.buffer_staging, default on): those buffers get their memory copy back. Pretend headset at 1.5 (13:51): lock time 150-280 ms per 10 s (worst 5-8 ms) -> 4 ms (worst 0.85 ms); 715-719 of 720 pairs; 1,268 copies, 43 MB; no errors; saves unchanged.

### BUG-014: slight depth mismatch between the eyes while moving
Status: fix built | Severity: 3 | Stage: 2 | Reported: PLAYTEST-2D, 2026-12-21 ("are the left/right images reaching my eyes at the exact same time?")
Checked: the right pictures reach the right eyes, as a pair, at the same moment (frame stamps: 720 of 720 pairs checked, 0 wrong; eye order step 0 for 720 of 720). But the game draws each eye as its own game frame, so the right eye shows the game ~7 ms later than the left (clock steps 4.5-10 ms, ~1,440 per 10 s). The game camera follows your character, so while moving it was in a slightly different place for each eye: the whole scene got a little false depth.
Result (13:53 run): you, "not gone" - see D-020.
Fix (vr.pair_same_moment, default on, live): both eyes of a pair use the camera (game-camera view) or table position (table view) of the pair's first eye, except across a camera cut - the same thing the 3D movie screen already did. Characters that move still differ by ~7 ms of their own movement; making the game draw both eyes at one game moment would need uneven game time steps, which crashed Harry Potter (its BUG-010).

### BUG-015: cutscenes and the intro judder - the game's own motion is uneven
Status: open, cause suspected | Severity: 2 | Stage: 2 | Reported: PLAYTEST-2D, 2026-12-21 (BUG-013 follow-up)
You (15:07 run): "makes no difference either way [Eyes Same Moment], and intro judder, cutscene judder, and intermittent in game movement judder are all present with either setting". So hypothesis 5 (BUG-014 eye offset) is not the cause of the judder.
Evidence, 15:07 run, with game time stepping evenly (6.2-7.1 ms per picture, timed by the headset):
- Intro and story cutscenes: the camera AND the characters change their step size by more than 1.7x from one picture to the next on 205-234 of every 300 pictures (spread 39-78%). The game's own cutscene motion is uneven, not the mod's clock.
- Gameplay: steady walking is even (0 uneven steps, spread 1-8%). The occasional judder lines up with headset frames the game missed (display time jumping 20-34 ms a few times per 10 s).
- Flat screen, no headset, uncapped (~480 pictures/s, 15:16): the intro camera stops moving for a moment about 100 times a second - a fixed ~10 ms rhythm.
Hypothesis: cutscenes and the intro follow the sound's playback position (the game uses XAudio2 2.7). That position moves in 10 ms chunks, so at 144 pictures a second each picture gets one chunk or two - uneven steps. On a 60 Hz monitor it hides better.
You chose to research this first.
Found (diagnostics.audio_clock, pretend headset, intro): the game reads its sound's play position (IXAudio2SourceVoice::GetState) once per picture, from one place (LEGOHobbit.exe+0x11C4BB6 at this load). At 144 pictures a second the value changes on only every other picture, and it follows real time - in 3D the two eye pictures are ~2 ms apart, then ~12 ms - so the intro's motion went small step, big step: 166-234 of 300 pictures uneven.
Try 1 (smooth by real time): no change, 231-233 uneven (real time itself is uneven between eye pictures).
Fix (cutscene.smooth_audio_clock, default on; needs a restart to switch on): the game gets a play position that advances by the game's own even frame clock, gently pulled toward the real one, never backwards, never more than 30 ms off. Sound itself is untouched. Intro with pretend headset: 0-3 of 300 pictures uneven (before 166-234); intro played to the title screen; no errors; saves unchanged. Installed 15:37.
Headset 15:39 (you): "Nothing has changed and the option in not in any of the menus". Log: the smoothing ran, and cutscene motion went to 14-25 uneven of 300 (was 205-234), so the game's motion is now even, but the judder you see is unchanged: this was not its cause. I had not put the switch in any menu - my mistake. Added "Smooth Cutscenes On/Off" to VR Options page 1 and the hold-View list; seen on screen in a test game, A switched it Off and back On.
SteamVR's own streaming log for 15:39 shows 2,641 of 18,010 headset frames with no new picture to send (earlier sessions today: 29-224). You say it is not the wireless link; "no new picture" points at the PC side handing frames over late, which fits that.

BUG-015 fix 2 (vr.whole_slot_steps, default on), 2026-12-21. You: "The judder in the intro and cutscenes is happening all the time, on a very regular (every second or so) cadence".
Evidence, your 15:39 log, intro and cutscenes (shown flat, one game frame per headset frame): the game clock held a picture still 11-18 times per 10 s and jumped 2-4 frames at times (steps 13.19..55.76 ms). The headset's predicted display times wobble; a slightly short one made my headset clock (fix from 5048393) hold the frame - about once or twice a second. In the pretend-headset test (16:15 run) the steps were 13.67..15.29 ms without wobble added; with no headset the clock was perfectly even, which is why my earlier checks missed it.
Fix: game time moves in whole headset frames (the predicted step rounded to a whole number of headset slots), so wobble can't freeze or stretch a picture; a truly missed headset frame still moves it two frames. Pretend headset with 1.5 ms wobble: steps 13.42..16.65 ms with the fix off, 13.82..14.03 ms on, 0 held either way (my pretend wobble is gentler than the real one). Installed 16:17.
BUG-015 headset 16:26 (you): "judder still in place". Log: frozen pictures gone (0-1 per 10 s, was 11-18), so they were not the cause. You: "the GPU is not stalling, other VR games run fine."
What the logs do show: the headset program shows only 70.2-71.9 pictures a second instead of 72, because about once a second its copy of the game's picture (a texture shared between the two programs - something other VR games don't do) waits 20-50 ms in the hand-off to the driver (copy_parts flush). Which side holds it up is not yet known.
Next (no extra steps for you): both sides now log each slow hand-off with its time (diagnostics.handoff_spikes in the game; lhobvr_copy_spike in the headset program, host patch 0014). Your next run of the intro shows which side and how regular it is.
BUG-011 headset 16:53 (you): "it forwards through the intro fine, but then it also forwards through the main menu scenes." The main menu's scenes look like story cutscenes. Fix: nothing fast-forwards from the end of the intro until 2 s of gameplay has been seen. Pretend headset, A held 40 s from the intro: fast-forward on in the intro, off at the main menu scenes while A was still held; back on for cutscenes after loading the save ("gameplay reached" 17:01:36). Installed 17:03.
BUG-015 hand-off timings, 16:53 run: game side 0 slow hand-offs. Headset program: 18 slow copies in 3 min (9-72 ms, all in the driver hand-off, every 2-15 s, not regular), plus other late frames; 70.5-71.9 pictures a second. The judder lives in the headset program.
BUG-015 dig-in, 2026-12-21 17:00-17:20 (no headset needed):
- Correction: the game-side hand-off log (diagnostics.handoff_spikes) only covers the fallback route; your game uses the direct GPU route, so its "0 spikes" proved nothing. The direct route's own stats: 0 missed headset frames per ~700 pairs, ~1 ms GPU wait per picture. The game side is fine.
- Graphics card time per game frame (new diagnostics.gpu_spikes, card timestamps, pretend headset): 0.2-4 ms on average - the card is lightly loaded, as you said. Big single frames (57-156 ms) only at scene changes/loading; in cutscenes a 27-40 ms frame every 10-30 s. Nothing in the game happens once a second.
- SteamVR's own count, your 16:53 run: 11,231 pictures from the headset program in 157 s = 71.5 a second, not 72. Each missing one is shown twice = a stutter every 1-2 s. That is the judder.
- Cause (hypothesis): the headset program tells the game to start its next picture at the same moment it starts its own GPU work (copy of the last picture, drawing, hand-over). Both programs then hit the card together; the headset program's copy/hand-over waits behind the game (9-72 ms seen) and it misses headset frames.
- Fix (vr.request_after_submit, default on; host patch 0015, --request-after-submit): the headset program sends the game's start signal only after its own work is handed to the driver, so the game draws in the idle gap. Built, checks green, installed 17:19. Cannot be tested without SteamVR.
- Note: your lhobvr.ini has vr.supersampling = 1.00 since 16:23 (it was 1.50); judder was the same at 1.0.
BUG-015 gameplay part, 2026-12-21 18:15-18:40 (user: "judder is gone in intro and cutscenes, though gameplay is still affected by uneven framerate display"):
- The 18:09 session: in gameplay the headset program missed frames when single game frames ran long. Two kinds: (a) the game's hand-over of its picture to the (hidden) monitor window took 35.6 ms once; (b) the game itself took 28-48 ms for an eye picture, with nothing created/loaded and no mod work.
- Not textures/buffers the mod sends (new per-frame count in the gpu_time spike lines: 0 in every heavy frame).
- New diagnostics.slow_frame_sampler (default on): a helper thread looks where the drawing thread is every 1 ms and logs the top places of each frame >2.5x usual (and >15 ms). Test game: slow frames sat in the game's Present call (exe+0x29A6EF calls IDirect3DDevice9::Present, vtable slot 17).
- Fix for (a): vr.skip_monitor_present (default on): while the headset program is connected and the game window hidden, the picture is not also sent to the monitor. New 10 s line "present: ... skipped, N took over 8 ms". Test game: 1440 of 1440 skipped, 0 slow, checks green. (b) needs the user's next session: the sampler will name where those game frames spend their time.
BUG-015 gameplay, 18:50 session (user: "when moving my head around but not moving Bilbo, the view is smooth, but as soon as I move Bilbo, and the game camera has to follow that, the movement is no longer smooth"):
- Delivery is now clean: SteamVR 8,318 presents, 4 dropped, 0 reprojected; host 71.8-72.2 fps, reused 0-2 per 4 s; eye pairs 720/720 right; game missed 0 headset frames in gameplay; monitor presents skipped 1446/1446.
- So the judder is in what the pictures show, not in how many arrive. Head motion is fixed up by SteamVR at the last moment; the camera following Bilbo is only as even as the game's own camera steps against the moments the pictures are shown.
- New diagnostics.motion_trace (default on): one CSV row per picture while the character moves (eye, headset moment, game time, camera and character position) in lhobvr-logs\motion-*.csv.
- Test game (pretend headset, 0.7 ms timing wobble, 1,100 pictures per eye while walking): per eye, camera and character steps are even to 0.1% (median), 2-3 camera steps and ~20 character steps per 1,100 off by >15%. Even in the test game; the user's next session's trace will show whether it is in the real headset.
- Note: "Eyes Same Moment" is Off in the user's settings (they tried both; no difference reported).
BUG-015 gameplay, 19:06 session motion trace (5,600 pictures per eye while walking):
- Per eye, camera steps are even (median 0.1%) except ~126 per eye in ~80 s (1-2 a second). At each, the game's clock stepped ~12.3-13 ms for one picture while the headset moment stepped 6.94 ms (sum over a pair: game ~20 ms vs headset 13.9 ms). That one-slot jump is the movement judder.
- Not reproduced in the test game (pretend headset, with 0.7 ms timing wobble and with requests 5-10 ms late via new dev.fake_request_late_ms): 0 such steps.
- Built: vr.display_step_account (default on): a step the clock had to guess because the headset moment was not known yet is taken off the next known step (one possible cause; never triggered in the test game). Recording now also logs the clock's own step choice per picture (by_display, disp_step_ms, step_ms, clamped, ahead_ms, applied) to pin the real cause in the next session.
BUG-015 gameplay, 19:23 session (user: "still the same, no change") - cause found in the clock details:
- At each extra camera step, a hidden frame with no headset target sat between the right eye and the next left eye (no_target). The game clock stepped ~6.6 ms for it, so the next left eye was a slot ahead. vr.display_step_account never triggered (the clock lost the last headset moment on that frame).
- Why: after the right eye, the game waits for the headset program's next request. The wait woke up (leftover signal, or the request still being written), the read found the old request, and the game drew a frame with no target (8 ms after the right eye, not a 20 ms timeout).
- Fix: vr.wait_for_new_request (default on): after a wake-up with no new request, keep checking for the request itself until the same 20 ms limit. New counts in the 10 s bridge line: stale_wakes, no_target_frames. Test game: 0/0 (it can't produce the race), checks green. Installed.
BUG-015 gameplay, 19:34 session (user: "Not fixed", tried 72/90/120 Hz):
- Hidden no-target frames almost gone (25 in 4 min; stale wake-ups ~700 per 10 s, i.e. nearly every pair - the wake-up signal is useless, the game now checks the request itself). Per eye, game motion now matches the headset moments it is given (uneven camera steps 27-46 per 6,200 pictures, was 126 per 5,300).
- Remaining: the headset program showed the previous pair again 0-4 times per 4 s at 72 Hz (2-11 at 120 Hz) while the game reports 0-1 missed frames per 10 s: the pair is finished a moment after the headset program looked. A repeat = camera stall then jump; head motion stays smooth (SteamVR corrects it).
- Fix (vr.pair_wait_ms, default 3 ms; host patch 0016 --pair-wait-us): when the due pair isn't ready yet, the headset program waits up to 3 ms for it before reusing the old one. perf_frame now logs pair_waits / pair_arrived / pair_wait_avg_us. Built, checks green, installed. Needs SteamVR to test.
BUG-015 gameplay, 19:47 session (vr.pair_wait_ms on): user "still not fixed". Host: repeats 0-17 per 4 s at 72 Hz, waits often succeed (pair_arrived). Stall report D-022; next is an A/B of the game clock (VR Options > HUD And Controls > Game Clock Headset/Even, = Harry Potter's clock).
Side note (sev-4, test tool): pressing Down very fast (~0.15 s apart) in VR Options toggled rows in a test run; at normal speed it doesn't. Watch for it.
BUG-015 gameplay, 20:12 session: Game Clock Headset vs Even - user: "neither setting makes a difference" (6th miss; headset clock is not the cause).
- New measurement (motion trace now records the game camera's heading and the eye view built from it): in a test game, camera POSITION and Bilbo move evenly (0.2% / 0.1%), but the camera's TURNING wobbles frame to frame (median 7%, ~1 in 4 steps >15% off, e.g. 1.13, 0.85, 1.48, 0.73 mrad per frame at a steady walk).
- Ruled out as the wobble's source: freezing game time within each frame (vr.freeze_clock_in_frame, default off), both eyes at one spot (vr.debug_same_eyes), and the game's own camera untouched (table.debug_game_view). It is the Hobbit's own camera behaviour. Flat that is a pixel or two; in VR you sit inside the camera, so the whole world wobbles exactly when the camera swings after Bilbo - matching the report. Harry Potter used the raw heading too, so its camera must turn smoothly by itself.
- Fix: play.camera_turn_smoothing (default 0.9): an alpha-beta tracker on the heading (steady turns pass without lag, cuts snap through). Test game: turning wobble 7% -> 1.9%, big uneven steps -70%; view trails the game camera by 0.01 deg median, 0.5 deg at the 99th percentile. VR Options page 2 "Smooth Turning On/Off" replaces "Game Clock". User's ini still has vr.headset_clock = false from their A/B (no difference either way).
