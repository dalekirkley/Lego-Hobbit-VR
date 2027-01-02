# The mod running on the Steam Frame itself (no PC)

Asked 2026-12-31: "Can we create a Steam Frame native version of the mod and make it as efficient as possible to get the frame rate as fast as possible."
Status 2027-01-01: playable on the headset; the user calls it "a lot better" and Cinema Mode's screen right. Mostly 30 to 36 pictures a second in play; 60 is not held. No installer for the headset yet (F4).
Settings in use, apart from the player's own: `vr.render_resolution = 4x3`, `vr.second_eye = from_depth`, `vr.steamvr_fills_in = true`, `vr.publish_when_ready = true`, `vr.pair_reserve = true`, `vr.max_fps = 60`, `render.edge_aa = false`.

## What "native" can mean
- The game stays a 32-bit Windows program; there is no source code to rebuild it for the headset's ARM chip. SteamOS runs it through Proton (Windows to Linux) and FEX (PC processor to ARM).
- Only our headset program (`lhobvr-host.exe`) could become real ARM code. It costs under 0.5 ms a picture on the PC, so that is a late, small gain.

## Evidence that it can work (read, not tried by us)
- Valve: 32-bit and 64-bit Windows programs run through Proton and FEX; OpenXR is supported. https://partner.steamgames.com/doc/steamhardware/steamframe/compatibility
- https://github.com/Sh1neSp4rk/SteamFrame_Standalone (one person's tests):
  - Deus Ex HR VR: 32-bit game + 64-bit OpenXR helper + a texture shared between the two, our exact shape. Worked, but at 18-36 pictures a second, and was removed for that and its few controls. Its game is Direct3D 11.
  - Left 4 Dead 2 VR and Portal 2 VR: a `d3d9.dll` beside a 32-bit Direct3D 9 game loads. Portal 2 needed `WINEDLLOVERRIDES=d3d9=n,b`.
  - Mods that patch DXVK's Direct3D code in memory have crashed (Halo MCC).
- DXVK shares simple 2D textures between Direct3D 9 and 11 since 1.10.1.
- No report of The Hobbit on a Steam Frame was found.

## Speed: measured on the PC, guessed for the headset
- Measured: in VR the game needs about 2.4 ms of processor time per eye picture (2026-12-27, one line of the log); flat in Dale 3.0-4.7 ms on average while walking (2026-12-20). i7-14700K. The processor is the limit.
- Measured: RTX 4090 about 1.6-2.5 ms per eye picture at 4408x2480.
- Budget at 72 Hz with two eyes: 6.9 ms per eye picture.
- Guess, not measured: the headset's processor under FEX is 3-5 times slower here, so 7-23 ms per eye picture. Full 72 is unlikely without large savings; 36 with SteamVR filling in every other picture is the realistic first goal.

## Savings, largest expected first
1. Draw both eyes from one game step (record the draw calls, replay them for the second eye). Removes the game's own work for half the pictures. Also removes the time difference between the eyes. Large and risky.
2. A square picture instead of 16:9. CORRECTED 2027-01-01: the first version said 44% of the width is thrown away. Wrong: the wide picture is squeezed into the square eye view (lens height/width 1, host stretches it), so all of it is used, only sharper sideways than up and down. A square picture of the same number of pixels looks more even; it saves work only where the width is above what the headset shows (1728).
3. Game effects off (SSAO, edge smoothing, depth of field, motion blur), shorter shadow and reflection passes.
4. 36 game pictures a second, headset at 72, with the head movement corrected on every one.
5. Foveated rendering (sharp only where you look): needs a way through Direct3D 9 on DXVK; unknown.
6. The headset program as ARM code.

## Plan, each step decides whether the next is worth it
- F0 (no mod, user): the plain game on the Steam Frame as a flat screen. Does it start, and how fast is it in Dale?
  - 60 or more: go on. 30-60: go on, 36 Hz goal. Under 30: stop, or settle for less.
- F1: today's mod unchanged on the headset, one picture per eye. Needs Developer Mode and a file connection.
- F2: a "Steam Frame" preset (savings 2-4), measured.
- F3: savings 1, if F2 shows the processor is the limit.
- F4: 5 and 6, package, a note in the README.
Known risks for F1: hooks (MinHook) under FEX, the handle sharing with Direct3D 9, `vr.protect_host` and other Windows-only tricks, save sync between PC and headset.

## Results
- F0, 2026-12-31, user: "Game starts, it averages over 60fps at 720p". Plain game, flat, on the headset. Place, lows, and processor and graphics load not reported; a frame rate cap is not ruled out.
  - 60 a second is at most 16.7 ms a picture. Drawn twice, once per eye, that is about 30 pairs a second; 36 needs 13.9 ms a picture, 72 needs 6.9 ms.
  - 1280x720 is 0.92 million pixels, 1728x1728 is 2.99 million (3.2 times). So the graphics chip may become the limit. Still to learn: which of the two limits it now (same walk at two picture sizes, no cap).

- F1 first start, 2026-12-31, started over the network, headset not worn. SteamOS 0.5.12, Proton 11.0-100 (ARM64), no launch options, no code changes:
  - The game exe is the same file as on the PC. Proton loads our d3d9.dll without an override. All hooks install.
  - lhobvr-host.exe starts with the runtime files of Proton (no Microsoft files needed beside it), reaches SteamVR/OpenXR 2.19.7, eye size 1728x1728, Frame controller profile bound, same graphics chip on both sides, game connected.
  - Opening scenes at 1280x720, no eye pictures sent yet: 134-163 pictures a second, 6.1-7.5 ms each, graphics chip 6.1-7.8 ms. So probably the graphics chip is the limit here, not the processor as guessed. Caution: the two times are nearly equal in every line, so the graphics time may include waiting; check with a second picture size. In the level: not measured.
  - Settings for this test: the player ini plus vr.render_resolution = game and diagnostics.gpu_time = true.
- On the headset: the backup of saves, settings and the game folder list is in ~/lhobvr/backup-before-mod. To remove the mod there: delete d3d9.dll and lhobvr* from the game folder.

- F1 in the level, 2026-12-31, worn by the user: "It was in 3D, it was smooth in that it didn't drop frames, but the fps was low". Log: 23-30 new pairs of pictures a second while the headset held 72. The game stood still about 8 ms per pair, waiting for the graphics chip before handing the pair over.

## F2: making it faster (in progress)
- `vr.publish_when_ready` (new, off by default, needs the D3D9Ex path): the game draws on, and the pair is handed over once the graphics chip is done with it. Not yet seen in the headset.
- `tools/frame/bench.sh`: a repeatable walk on the headset without wearing it (made-up headset requests, copied saves, real saves checked afterwards).
- One run each at 1280x720, 2026-12-31, eye pictures a second (two make a 3D pair):

| Run | Standing | End of the walk | Wait per pair |
|---|---|---|---|
| as before | 87 | 60 | 7.22 ms |
| publish_when_ready | 109-112 | 78 | 0.00 ms |
| publish_when_ready, SSAO, lens filter, water distortion, ring effect and edge smoothing off | 81-82 | 61 | 0.01 ms |

- Read with care: the third run had less to draw and was still slower than the second, for a reason not known. So two runs can differ by about 25% for reasons other than the setting, as much as the gain itself. That the wait is gone is certain (measured directly); the size of the gain is not. Needs repeats.
- The low-settings and 640x360 runs never reached the level (script trouble, since changed). No result. bench.sh now also logs clock speeds and temperature, to explain differences between runs.
- A second series (low, publish_when_ready again, 640x360, low again) was started and cut off when the headset dropped off the network at 00:01 on 2027-01-01.
- After such a cut, check on the headset: the game closed, lhobvr.ini equal to lhobvr.ini.player, pcconfig and real saves unchanged.

### Repeats, 2027-01-01 (1280x720 unless said; eye pictures a second)
| Run | Standing | Last 5 s of the walk |
|---|---|---|
| A as before (3 runs in all) | 85-87 | 58, 58, 60 |
| B publish_when_ready (3 runs) | 109-112, one run 75-82 | 76, 77, 78 |
| C B + low settings (2 runs) | 124-130 | 84, 92 |
| D C at 640x360 (1 run) | 130 | 94 |

- C = SSAO, lens filter, water distortion, ring effect, bloom and edge smoothing off, shadows 1, shaders 1.
- publish_when_ready: about +30% while walking, in all three runs.
- All the low settings together: about +10-20% on top, for a plainer picture.
- D against C: a quarter of the pixels, 5-11% faster. So the number of pixels is not the main limit. The "gpu" time is first to last work of a picture and includes waiting for the game to send the next piece, so it does not show a busy graphics chip.
- One B run stood still at 75-82 instead of 110 and was also slower in the mod's own work: something else on the headset was busy, or heat (95 C in that run, 75-88 C in the others). Not explained.
- Midnight: a test start came up at 00:11, after the script had put the player's settings back, and ran to the opening scene with the real profile. No save written. bench.sh now waits for and closes a late start.

### What limits it, 2027-01-01 (one run each, standing / last 5 s of the walk)
| Run | Standing | Walk end |
|---|---|---|
| E B + the game's drawing thread on | 115 | 75 |
| F C at 2560x1440 | 81-96 | 70 |
| G C + drawing thread on | 130 | 86 |
| H C + shadows 0 | 126 | 85 |
| I C + steamvr_fills_in (stand-in headset, so the new waiting itself was not exercised) | 128 | 88 |

- Busiest threads in B-like and C-like runs: the game's main thread 91-95% of a core, DXVK's command thread 64-88%. The processor work per picture is the main limit at 1280x720; no free core helps it.
- The drawing thread gives no clear gain and would break the eye order (D-008): dropped. Shadows off gives nothing over shadows 1.
- Four times the pixels costs 20-35% of the speed. A sharper picture is affordable, not free.
- So foveated rendering (fewer pixels at the edges) can win back only part of that; it does not touch the processor work.

### Motion Smoothing (user's tip, 2027-01-01)
- The headset has hardware motion estimation (vrcompositor: InitCVPOpticalFlow) and steamvr.motionSmoothing is on; the user has it on for this game too (steam.app.285160 motionSmoothingOverride 1).
- Last night it did next to nothing: our headset program sent the old pair again whenever no new one was ready, 72 times a second, so SteamVR saw no shortage (9251 presents, 49 reprojected).
- New, off by default: `vr.steamvr_fills_in` (host patch 0024, `--new-pairs-only`): in 3D, wait for the new pair (up to 100 ms, sleeping) and send only that. `vr.recover_reserve` is off with it. Hypothesis: SteamVR then runs the game at 36 and makes every second picture. Valve's page does not say when smoothing starts, so the worn test decides.
- Look for in the worn session: vrcompositor.txt "reprojected" count, host log pair_waits/reused, lhobvr.log pairs a second.
- Set on the headset for that test: both new settings, edge smoothing off, and in the game's pcconfig SSAO, lens filter, water distortion, ring effect, bloom, edge smoothing off, shadows 1, shaders 1. The files as they were: ~/lhobvr/before-speed-test.
- Later: XR_EXT_frame_synthesis (depth + motion) is what Valve recommends; needs the game's depth picture.

### Worn test 2, 2027-01-01 10:57, and what followed
- User: "About the same, resolution is unusably low." (1280x720, low settings, publish_when_ready, steamvr_fills_in.)
- Log: in 3D play 48-62 eye pictures a second, so 26-32 pairs; the host sent only new pairs (reused 0-4 of 300, xr_fps 29-33); SteamVR reprojected 2591 of 8688 (the worn test before: 49 of 9251). So the sending works. Whether real motion smoothing or only head-turn correction filled the gaps is not known: no log says it.
- At 1280x720 the HUD panel never came on (0 HUD draws on it); at 1440p, square and 4x3 it does. Cause not looked for; 1280x720 is no longer used.
- vr.supersampling does nothing with a fixed size such as `game`; the user tried it from the menu.
- New size `vr.render_resolution = 4x3`: SteamVR's height, width 4/3 of it (2304x1728 here, 4.3 times the pixels of 1280x720). vr.supersampling works with it.
- Square (1728x1728) was tried first: the game cuts its menus off at the sides in anything narrower than 4:3; its AspectRatio setting 1, 2, 3 changes nothing.
- hud_panel: a narrower picture keeps its shape in the middle of the panel (the code assumed 16:9).

| Run (low settings) | Standing | Walk end |
|---|---|---|
| square 1728x1728 | 116 | 87 |
| 4x3 2304x1728 (2 runs) | 107-112 | 75, 75 |
| 1280x720 again, for comparison | 124-130 | 84-92 |

- So full sharpness costs about 10-15%. The game's own processor work per picture stays the limit; each 3D pair needs it twice.

### One game picture per pair: `vr.second_eye = from_depth` (built 2027-01-01, user said yes to the trade)
- The game draws one eye. The mod makes the other from that picture and the game's own depth (INTZ texture `g_SceneDepthTex`, full size, stored depth = a + e / distance with a, e from the camera record at +0x100, [10] and [14]). Both eyes look exactly the same way here (turned 0.00 deg), so every surface only shifts sideways by 0.5 * scale * eye distance / distance.
- The depth has to be read when the final filter starts: later the game stamps the minimap's outline into it, then wipes it for the interface. Read at the end of the frame it gave no shift at all (two equal pictures, which looked right by eye: only measuring showed it).
- Places the drawn eye cannot see are filled with the mirrored background beside them (`dev.show_second_eye_gaps` shows them in pink). See-through things (glass, water, glow, smoke) get the depth of what is behind them. The 3D movie screen still uses two drawn pictures.
- Check: shift left/right measured in patches, made against drawn by the game. PC: 186 places, median 0.11 px off, 90% within 0.26, none over 1.5. Headset: 129 places, median 0.15 px, 90% within 0.44, 2 over 1.5 (true shifts 1-60 px).
- A crash while building it (endless recursion through the mod's own draw hook, twice on the PC, never on the headset) is fixed.

| 2304x1728, low settings | Pairs a second standing | Walk end |
|---|---|---|
| both eyes drawn | 54-56 | 37 |
| from_depth, run N1 | 72 (the headset's rate) | 67 |
| from_depth, run N2 (right after N1, 95 C, recon on) | 72 | 66 |

- Not known yet: how it looks worn, and the speed worn (SteamVR takes its share then; the worn test before gave 26-32 pairs).
- The graphics chip now works 12.6-14 of 13.9 ms a picture at 903 MHz: it is now close to being the limit too, so vr.supersampling below 1 may now help.

### Worn test 3, 2027-01-01 12:08-12:14 (from_depth), and what followed
- User: "It's better, but there is a very noticeable fringe effect. Aim for 60fps and switch the headset to 120Hz."
- Log: 36-54 pairs a second in play (about 40 once at 120 Hz), game 13-20 ms, gpu 15-24 ms a picture: 60-70% of the speed not worn. The refresh rate went 72 -> 108 -> 120 during the session; SteamVR had already saved 120 Hz for this game, nothing changed there by us.
- Fringe: a ghost line of a near thing's colour along the far rim of every filled-in strip. Cause: strips under 2 pixels wide were taken for the near thing itself. Fixed in second_eye.hlsl; the background within 4 pixels of an edge is also fetched from further out now (the game softens its edges). Strongly wrong pixels: filled-in places 20.9 -> 18.5%, beside them 12.0 -> 9.9%; the line is gone to the eye at 2x zoom. Not seen worn yet.
- Cheaper search: two tiny passes first find the largest shift in reach. Same picture.
- `vr.max_fps = 60` (host patch 0025): each pair shown for the same number of refreshes, 2 at 120 Hz; log line lhobvr_pair_pace says how many refreshes each was shown. Logic unit tested; not yet run with a real headset session.

| Not worn, walk route, low settings | Standing | Walk end |
|---|---|---|
| 2304x1728, screen pretended at 72 Hz | 72 | 71 |
| 2304x1728, pretended at 120 Hz | 94 | 69 |
| 0.8 (1840x1376), pretended at 120 Hz | 107-109 | 81 |

- Set for the user: vr.supersampling 0.8, vr.max_fps 60. `tools/frame/watch_worn.sh` records chip speeds and busy threads during the next worn session.

### Worn test 4, 2027-01-01 12:46-12:50 (0.8 size, vr.max_fps 60, 120 Hz), and what followed
- User: fringes fine; the speed pulses (half a second fine, then half a second faster); intro etc. squashed.
- Pulse, two causes. (1) Busy places: pairs shown for 2 and 3 refreshes in turns (60/40). (2) The game clock used the average picture time of the last ~20 pictures, so after each change the game ran too fast or too slow until the average caught up. Measured in the session's motion recording: game time / shown time 0.77-1.43 (5%-95%), 46% of the pictures more than 15% off.
- `vr.pair_clock`: the game moves on by whole refreshes between the headset's requests. PC, pretended 120 Hz headset changing between 2 and 3 refreshes every half second (`dev.fake_pulse`): 0.99-1.00, 0% off; old clock in the same run 0.68-1.22, 49% off.
- `vr.steady_fps` (host patch 0026): where 60 can't be kept every pair is shown one refresh longer (40), back to 60 once the work has fitted for ~100 pairs; a failed return doubles the next wait. Unit tested only; lhobvr_pair_pace logs now_per_pair and the work time.
- Squashed: the 4:3 picture was put on a screen fixed at 16:9. The game draws everything in the right shape in 4:3 (with bars), so the screen now takes the picture's shape, same width (patch 0026, log lhobvr_screen_shape). Not seen in a headset yet.
- Direct3D 9 runs the processor in low-precision mode: doubles holding absolute times get rounded (up to tens of ms on a PC that has been on for days). Absolute times must stay whole numbers. The pretend headset had this fault, which halved its speed on the PC.
- Don't run the PC game and the headset game at the same time: Steam on the headset then asks a question about cloud saves and holds the start. The speed tests R1-R3 (smaller picture, no shadows) did not run because of it.

### Worn test 5, 2027-01-01 13:34-13:42 (72, 120 and 144 Hz tried), and what followed
- User: not squashed any more; "pulsing is less obvious but still there, tried a few refresh rates".
- Log: the game clock was right (1.00-1.01 over 6738 pictures), but the pairs were still shown for uneven times: 2 and 3 refreshes mixed at 120 Hz, 1 and 2 at 72 Hz, 2 and 4 at 144 Hz. 41-50 pairs a second. Request to finished pair: 26-37 ms.
- Cause: called late, xrWaitFrame answers at once for the first refresh that can still be made, it does not wait for the next one. Holding back 1.5 refreshes from its last answer (patch 0025) gave one and two refreshes in turns. Repeated without wearing it: 72 Hz, size 1.35, real SteamVR path: 100 pairs for 1 refresh, 200 for 2, of 300.
- Patch 0028 (`TurnClock` in host/pair_pace.h): the calls come on a fixed beat of n refreshes, clear of the change between two refreshes. Same test: 300 of 300 for 2 refreshes, in every window after the first seconds.
- Patch 0027, `vr.pair_reserve` (default off): one finished pair waits in reserve, so every pair has two turns to be made. Costs one pair of delay for what the controls do; head turning is not affected.

| Not worn, 72 Hz, size 1.35, real SteamVR path | Pairs a second | Shown for 1/2/3 refreshes, of 300 | Host waited for the pair |
|---|---|---|---|
| before | 43-45 | 100/197/3 | |
| fixed beat, no reserve (2 builds, 3 runs) | 36.0 | 0/300/0 | 1.1-2.0 ms on average |
| fixed beat and reserve | 36.0 | 3/294/3 | never |

- "Shown" counts the times SteamVR plans. A pair handed in late can still miss its moment, which the count does not show; hence the reserve is on for the headset. Its 3 and 3 of 300 came from a beat just beside the change between two refreshes: the beat now moves away when that happens (unit test fails without it, passes with it). That last change has not run in an awake headset.
- At the player's own size (0.8) and 72 Hz with the reserve, the older build held 72 a second, 300 of 300, not worn.
- Not tested: 120 Hz. From 14:16 on the unworn headset went to standby within seconds, SteamVR took no pictures and the game never reached the level (runs A1, B1, B2, C1).
- Refresh rate for this game set back to 120 Hz (it stood at 72 after the user's tries): `vrcmd --set-settings-int steam.app.285160.preferredRefreshRate 120`.

### Worn test 6 (2027-01-01, 15:07-15:16): "It's a lot better"
Build 7f8657f. The player tried 120 and then 72 Hz, and sizes up to 2.50, and ended at size 1.00 with cutscenes flat. All windows with the game drawing (loading and menus included):

| Refresh | Refreshes per picture | Pictures a second | Windows of 300 |
|---|---|---|---|
| 120 | 2 / 3 / 4 | 60 / 40 / 30 | 18 / 6 / 10 |
| 72 | 2 / 3 | 36 / 24 | 9 / 4 |

At 72 Hz and 2 per picture 2193 of 2700 were shown for exactly 2. So 60 is not held in play; the steadiness is what improved.

### Cinema Mode (D-029)
Build with patch 0029 and the BUG-038 fix installed on the headset 2027-01-01 about 16:00, `play.cinema` off. Checked on the PC only (3D from depth against drawn by the game: 186 places, 90% within 0.52 px). Its speed on the headset is not measured.
- Worn once (16:19-16:24): looks good, but 4:3 in 3D. Fixed with `play.cinema_wide` (D-029), installed about 16:44. Pictures checked on the PC; a run on the headset to check the receiving end stayed on standby (not worn), so look for `lhobvr_screen_wide` in the next host log.
- Worn again (17:38-17:43, build 56a9597): "Screen ratio is fixed"; the host log shows 0.5625 arriving. Windows of 300 at 120 Hz: 1 at 60, 3 at 40, 14 at 30 a second; at 72 Hz: 6 at 36, 1 at 24 (loading and menus included).
