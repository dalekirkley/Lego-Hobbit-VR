# Decisions (append-only)

### D-001: Mod the normal D3D9 program, not the DX11 one
Date: 2026-12-20  Stage: setup. Agreed by the user 2026-12-20 (Q-001).
Chose: `LEGOHobbit.exe` (32-bit, Direct3D 9), the one Steam starts.
Rejected: `LEGOHobbit_DX11.exe` (64-bit). It crashed at the same place in every logged run, and the archives hold no DX11 level or shader data. See TARGET_PROFILE.
Cost: we keep the 32-bit memory limit and the two-program design. Gain: most of the Harry Potter mod carries over.

### D-002: Build path: reuse our Harry Potter mod and the fear-vr host
Date: 2026-12-20  Stage: setup. Agreed by the user 2026-12-20 (Q-001).
| Candidate | Licence | Finding | Verdict |
|---|---|---|---|
| Our Harry Potter VR 0.9.0 + DR-89/fear-vr host | MIT | Proven on this PC and headset; same bitness and graphics type | **Use** |
| [elliotttate/vrframework](https://github.com/elliotttate/vrframework) | MIT (derived from praydog's REFramework, MIT) | D3D11/12 only; describes itself as a scaffold, with unfinished parts | Not needed |
| vorpX | Commercial, closed | Does not list The Hobbit; lists LEGO Lord of the Rings | Cannot build on it |
| NVIDIA stereo switch in the game (`AllowNVIDIAStereo`) | Part of the game | Suggests the game was made with stereo in mind | Clue only |
| [QuickBMS TT Games scripts](https://github.com/linterniGamer/Tt-Games-quickbms-scripts) | None stated | Lists The Hobbit archives | Not needed, nothing copied |
| [TTGamesPatcher](https://github.com/AlubJ/TTGamesPatcher) | None stated | Changes the exe to get round an archive check | **Do not use** (our DRM rule) |

No VR mod and no free-camera or field-of-view mod for The Hobbit was found (searches on 2026-12-20). PCGamingWiki refused automated reading, so its page was not checked.

### D-003: Start from what the user liked in Harry Potter
Date: 2026-12-20  Stage: setup
Game camera as the default view; table-top as an option; HUD on a floating panel; cutscenes on a screen, flat or 3D movie with strength; hold A to fast-forward; VR Options in the pause menu; seated; left-handed default, switchable.
Not planned: first-person, physics hands, full-body tracking. The user ruled these out for Harry Potter; assumed to hold here (Q-004).

### D-004: No-reply address for commits
Date: 2026-12-20  Stage: setup
This repo's git identity is the GitHub user name with a no-reply address, set for this folder only, so the user's email does not become public.

### D-005: Get in with a stand-in d3d9.dll
Date: 2026-12-20  Stage: 0
Chose: our own `d3d9.dll` next to the game, which passes everything on to Windows' real one. No official mod support or mod loader exists for this game, and this needs no change to any game file.
Safety: steps aside for an unknown game version, a safe-mode file, or `features.vr_enabled = false`.

### D-006: Test runs use their own settings and saves
Date: 2026-12-20  Stage: 0
Found: the player's two 100% saves live in Steam's cloud storage, and the game autosaves into whichever slot is loaded.
Chose: `dev.test_profile` gives the game a separate settings folder and a stand-in for Steam's storage interface (only the file functions). If either cannot be put in place, the process ends rather than use the real ones. Steam's ownership check is not touched.
Every test run compares the real saves before and after.

### D-007: The flat game keeps its own vsync
Date: 2026-12-20  Stage: 0
`render.no_vsync` is off by default, so a player sees no change in Stage 0. Stage 2 will need it on in VR.

### D-008: Camera hook: change only real camera records
Date: 2026-12-20  Stage: 1
Found: the game calls its camera function about 96 times a frame, but 46 of those calls only turn lights and effects around.
Chose: the hook changes a result only when the call comes from the place that builds camera records (exe+0x1AA918), and never for HUD cameras. Harry Potter did not need this.
Safety: the mod checks at start that this place still calls the camera function, and does not hook otherwise.

### D-010: Keep vsync on in flat play (BUG-003)
Date: 2026-12-20  Stage: 1
The game starts with vsync off even when its setting says on. `render.flat_vsync = on` (default) keeps vsync on, so the flat screen shows one picture per refresh. VR will set its own pace through `render.no_vsync` in Stage 2.

### D-009: The thread setting moves to Stage 2
Date: 2026-12-20  Stage: 1
`render.render_thread` was planned for Stage 1, but nothing needs it yet: the camera can be found with the game's own setting. It returns in Stage 2, where the two eyes depend on it, so the settings file never shows a setting that does nothing.

### D-011: Stage 2 is built from Harry Potter's finished VR parts
Date: 2026-12-20  Stage: 2
Ported (MIT, our own earlier work, see THIRD_PARTY_NOTICES): the 64-bit headset program built from fear-vr with Harry Potter's 12 patches (renamed `lhobvr-host.exe`, shown in SteamVR as "LEGO The Hobbit"), the game-side bridge, D3D9Ex sharing on the graphics card (`vr.d3d9ex`), the even game clock (`vr.even_frame_clock`), the game-settings code and the window and screen-mode handling. New for The Hobbit: `stereo_view` (only the game-camera view; the table-top view and the comfort parts of Harry Potter's view code come later), and the lens fields in the camera record (+0x340 vertical FOV, +0x348 height/width; Harry Potter had them at +0x40/+0x48).
Found by reading a few hundred bytes of the running game's code after BuildView with `tools/disasm.py` (runtime only, at most 4 KB, nothing from the image written to disk; same rule as Harry Potter's D-005).
Not ported: Harry Potter's stutter probe and sleep watch (they depend on its HUD panel), and its font reader (later stage).

### D-012: What the mod changes in the game's settings while VR is on
Date: 2026-12-20  Stage: 2
In VR the mod sets, in the game's own `pcconfig.txt` before the game reads it: the picture size SteamVR recommends (16:9, 3936x2216 on the Steam Frame at supersampling 1.0, `vr.render_resolution`), the game's drawing thread off (`render.render_thread = off_in_vr`: with it on, the game builds cameras a frame ahead of the picture, so a picture could belong to the other eye), and motion blur, speed blur and depth of field off (they blend in the previous frame, which in VR is the other eye). Edge smoothing stays on. The game runs in a window at the headset size; the monitor's vsync is off (the headset sets the pace).
The player's own values are kept in `lhobvr-game-settings.txt` and come back when a flag is turned off, the mod is off or in safe mode, or the mod is uninstalled (`tools/uninstall.ps1` now restores them). The first change also keeps an untouched copy, `pcconfig.txt.lhobvr-backup`. Test runs change only the test profile's own file.
Cost: playing flat with the mod installed also uses these settings (a large window, no blur). Turning `features.vr_enabled` off puts everything back.

### D-013: Reuse Harry Potter whenever it already has the piece
Date: 2026-12-20  Stage: 2
The user: "Use everything from harry potter... no need to reinvent the wheel." From now on every feature starts by copying Harry Potter's finished code, whatever stage it was built in there, and Harry Potter's bug list is checked before each headset test. First case: its controller layer (its Stage 3) is in Stage 2 here, because the headset test cannot be played without it (BUG-007). Stage 3 here shrinks to checking and tuning it.

### D-014: How the views tell menus, cutscenes and play apart in The Hobbit
Date: 2026-12-20  Stage: 2 (Harry Potter port, views)
Chose: Harry Potter's views (`tabletop`, `view_align`, `vignette`, `osd`) replace the slimmer `stereo_view`. The Hobbit's scene signals: **front end** (logos, title, main menu, save slots) = the game has not built its camera target (the active character) for 30 frames; **cutscene** = the picture is letterboxed; **pause** = 19 or fewer camera records. Character position = exe+0x10C2310 (confirmed), read safely.
Why: camera-record counts alone overlap between the main menu (27) and play (24-28), so Harry Potter's count-based rules would not work unchanged.
Checked (fake headset): main menu and save screens stay flat; loading Erebor gives "the player has control" and 3D at 144 fps; pause goes flat and back; table view switches live.
Also: 9 settings Harry Potter's copied code reads (cutscene 3D distances, headset copy workers, debug switches) were missing and are added with Harry Potter's defaults; settings marked for a later stage that the code reads now count as current, because a later-stage setting is not loaded and read as 0 (this made `table.world_scale` 0 and the eye camera infinite on the first run).

### D-015: Story cutscenes are found by "no character camera + 20-26 camera records"
Date: 2026-12-20  Stage: 2 (Harry Potter port, cutscenes)
Found: The Hobbit draws its cutscene black bars itself. In VR every viewport stays full size (4408x2480) and the game's lens stays 16:9, so neither a viewport check nor the lens can see a cutscene (the letterbox check in D-014 never fired in the opening cutscene).
Chose: cutscene = the game builds no character camera target and has 20-26 camera records. Measured: opening story cutscene 22 records, no target; main menu 27; logos 15; intro flyover 17; pause 19 with a target; play 24-28 with a target. The letterbox check stays as a second way in.
Assumed: later cutscenes (inside levels) look the same; the headset test or the next fake-headset runs must confirm.
Checked (fake headset, new game without saving): the opening cutscene was detected and shown in the cutscene view; holding A gave "fast-forward ON" for exactly the 6 s held; game frames stretched to ~60 ms (4x); the cutscene took 64 s against 83 s without fast-forward (6 s x 3 saved = 18 s); play started normally after it.
Ported: `cutscene_ff` (flag cutscene.fast_forward_hold) and Harry Potter's settings cutscene.fast_forward_button / _speed / _story_only; xinput_hook::PollIfIdle (the game stops reading the controller during cutscenes).

### D-016: The Hobbit's HUD = everything drawn after the final filter
Date: 2026-12-20  Stage: 2 (Harry Potter port, HUD panel)
Found (shader survey, diagnostics.recon): Harry Potter's rule (a sprite shader with kTint + uvOffset01 drawing onto the screen) finds nothing here. The Hobbit draws the whole frame into a picture of its own, runs a final filter (shader g_MainFilterVS), draws the HUD into that finished picture (about 17 draws: two 2D sprite shaders plus 3D icons), then copies it onto the screen in one draw.
Chose: HUD = draws into the finished picture after the last g_MainFilterVS pass, before the copy. They go to Harry Potter's panel (host patch 0009) in the headset view; flat screens (menus, cutscenes) keep the HUD as before. Harry Potter's rule stays as a second way in.
Also: glows the game adds on top (DESTBLEND = ONE) leave the panel's see-through value alone; before this a dark solid block covered the middle third of the panel. After: the only solid parts are the map and the text.
Also: the shared HUD name is now "Local\LegoHobbitVR_HUD" in both the mod and the headset program (patch 0009 updated, headset program rebuilt), so a Harry Potter game on this PC can never share it. The viewport hook stays The Hobbit's own and passes each viewport to the panel.
Checked (fake headset): the map and "Press F2" text left the 3D picture; ~1,400 HUD draws a second went to the panel picture; the saved panel picture shows the map and the text on a see-through background. Not yet seen: the panel itself in the headset (the pretend headset stands in for the headset program).

### D-017 — VR Options: opened by holding View, drawn by the mod
Date: 2026-12-21  Stage: 2 (port of Harry Potter's D-038, user's order D-013)
Found: Harry Potter's pause-menu hooks (AddItem / PauseDraw / PauseControl) have no match here. The Hobbit's menus are scene data (strings such as `SceneNode`, `SimpleExpandTemplate`, `AnimObj_Colour_Selecting` next to the menu text in memory); a cursor search found no plain menu object to hook. Adding a real line to the game's pause menu would mean reverse-engineering that UI system: days, no guarantee.
Chose (user, option C "both, combo first"): Harry Potter's rows, steps and saving unchanged, in one list instead of two pages, plus Close. Hold View (Back; the Steam Frame's left View button) for 1 s to open or close; up/down choose, left/right change, A acts, B closes. While the rows show the game gets no input. A short View press is handed to the game after release (~120 ms late), so the game's own View screen still works. Drawn on the back buffer at Present with the mod's 5x7 block font (osd.cpp, now with every capital), one Clear call per line (one long list lost its first lines whenever the chosen line was not the first).
Later (separate work): try again to add a "VR Options" line to the game's own pause menu.
Not ported now: `game_font` (Harry Potter draws only the "Return To Play Area" message with it, from a font texture CRC of that game; it needs ex_pools' texture watch and The Hobbit's font found first).
Checked (pretend headset): rows open after the hold, all 12 lines show in the game-camera and table views, Free Camera and HUD Size change and save, Reset asks once more then resets, B closes, a short View reaches the game.

### D-018 — VR Options line in the game's own pause menu
Date: 2026-12-21  Stage: 2 (second door of D-017; user: do it here)
Found: D-017's "menus are scene data" holds only for the title screen. The in-game pause menu is Harry Potter's immediate-mode menu: menu table at exe+0x132F654 (pause = id 2, draw exe+0x9A9040, control exe+0x9A8D00), one line printer exe+0x3E4530, menu object at exe+0x1798810 with Harry Potter's fields shifted (chosen +0x40/+0x48, A +0x70, B +0x78, lines +0x9C). Details in TARGET_PROFILE.
Chose: Harry Potter's approach. A "VR Options" line printed right after Options (not before Quit as in Harry Potter, where it was the natural slot). Choosing it opens the rows IN the pause menu, in the game's own font, two pages of 7 as in Harry Potter (Supersampling, View Box, Free Camera, Cutscenes, 3D Strength, HUD And Controls, Back / HUD, HUD Distance, HUD Size, Main Hand, Return To Play Area, Reset, Back). Up/down are the game's; left/right change; A acts; B goes back a page, then to the pause menu. Lines below ours are counted one lower around the game's control call. The rows close if the pause menu goes away. Holding View stays as the second door: inside the pause menu it opens these rows, elsewhere the mod-drawn list (D-017).
Fixed on the way: the draw sets the last line from what it printed, and the printer skips lines past it, so the 7th row needs the last line widened first.
Safety: hooks only on build 475949 after checking the printer's 16 opening bytes, the draw's and control's opening bytes (addresses masked), and the call before exe+0x9A9174. Otherwise only the View door works.
This also covers most of `game_font`'s point: the rows are in the game's own lettering.
Checked (pretend headset): line shows and highlights; rows open with all 7 lines; page 2 and back; B returns to the pause menu on our line; View Map opens the map, Options opens Options, Quit Game asks "Quit Game?" (cancelled); View held in the pause menu opens the rows; Start while open resumes and closes them. Real saves unchanged.

### D-019 — The rest of Harry Potter's pieces: what was ported and why the others were not
Date: 2026-12-21  Stage: 2 (port, D-013)
Ported:
- `sleep_watch` (logs who makes the drawing thread sleep). It found the only Sleep on the drawing thread: the frame limiter at exe+0x152A40 (build 475949). The limiter aims for 10,000 fps (no limit), but caps at 60 fps while [[exe+0x168E8A4]+0x74] is zero (startup screens and loading). Every eye is a game frame, so 60 would halve the headset's rate.
- `load_cap` → `perf.no_loading_cap` (default on, live). It makes the jump that picks 60 unconditional (`jne` → `jmp` at exe+0x152B1F) after checking the surrounding code bytes. Confirmed: with it on, the drawing thread no longer sleeps (sleep_watch logged 1..16 ms sleeps from exe+0x152BDE before, none after).
- `hitch_probe` (`diagnostics.hitch_probe`): it logs stutters with what happened in them. Harry Potter's version timed d3dx9_41; The Hobbit compiles through `D3DCompile` (D3DCOMPILER_43.dll), so that call is timed instead. The probe leaves CreateVertexShader to `hud_panel`.
Not ported:
- `shader_pairs` / `shader_rules`: in a whole run from start-up into a level, the game made 0 `D3DCompile` calls (its shaders come pre-built). Its CachedShaders folder stays empty. There is no compile stall to hide.
- `motion_blur`: The Hobbit does have shader motion blur (`vs_prevView`), but it also has a `MotionBlurEnabled` switch in pcconfig.txt, which the mod already turns off in VR (D-012, `render.no_motion_blur`). Harry Potter had no such switch. If smearing is still seen in the headset, port it then.
- `recon`, `ctab`, `watch`: tools for finding the camera, which is already found (camera_hook). `ex_survey`: sizing for the D3D9Ex switch, which ex_pools already covers.
- `target_ring`: Harry Potter's spell-target rings. Port it only if The Hobbit shows a floating aiming ring.


### D-020: Stall report - judder and depth mismatch (BUG-013, BUG-014)
Date: 2026-12-21  Stage: 2
You, after three fixes: "they are not gone".
Tried: (1) supersampling 1.0 (you rejected: not the GPU); (2) frame-stamp read never waits (no change); (3) buffer memory copies + same-camera pairs.
What (3) changed (13:53-13:57 run, sharpness 1.5): the game now delivers every pair on time - 0 missed headset frames in every 10 s (before: 4-7), lock waits 4-8 ms per 10 s (before: 150-280). The headset program still re-shows an old picture for 0-6 of 300 headset frames, 11-17 in some stretches, and SteamVR runs at 70.6-72.0 instead of 72. Those come from waits inside the graphics driver and SteamVR (Flush and xrEndFrame block for 8-33 ms), not from the game.
Unknown: whether what you see is (a) the headset side - visible when only your head moves - or (b) the game's camera moving unevenly as it follows the character (the log shows the game camera's movement step varying up to 60x its average while walking), which only shows when the character moves. The two need different fixes.
Asked: stand the character still and only move your head.

### D-021 — Judder (BUG-013/015): second stall, ask for a capture
Date: 2026-12-21  Stage: 2
Tried since D-020: buffer copies (lock waits 150-280 ms -> 4 ms), headset-timed game clock, rounding fix, eyes-same-moment (no difference), smooth cutscene sound clock (game motion even: 205-234 -> 14-25 uneven of 300). You see no change from any of them.
Evidence now: game side is even; headset program delivers fresh pictures at ~72/s with 0 reuses most of the time, but has single frames where it blocks 20-45 ms in its GPU flush (a few per 5 s). SteamVR's streaming log shows 2,641 of 18,010 frames with no new picture for 15:39 (earlier today 29-224). You say it isn't the wireless link.
Next: stop guessing. Ask for a SteamVR screenshot (taken in the headset) of fpsVR's frame-time graph during a cutscene, so I see exactly the spikes you see.

### D-022 — Stall report: BUG-015 gameplay judder (camera following Bilbo)
Date: 2026-12-21  Stage: 2
Tried (each built, checked without the headset, installed; user: "not fixed" after each):
1. vr.request_after_submit (host 0015) - fixed intro/cutscene judder (confirmed), not gameplay.
2. vr.skip_monitor_present - SteamVR now 0 reprojected, but gameplay unchanged.
3. vr.display_step_account - never triggered.
4. vr.wait_for_new_request - hidden no-target frames down from ~1/s to 25 in 4 min; per-eye game motion now matches the headset's display moments (uneven camera steps 27-46 per 6,200 pictures). User: not fixed.
5. vr.pair_wait_ms (host 0016) - the headset program waits up to 3 ms for a late pair; repeats at 72 Hz were already only 0-4 per 4 s and many waits succeed. User: not fixed.
Evidence: every measure we log now says delivery and game timing are even, yet the user still sees judder while the camera follows Bilbo, and none while only the head moves. So either what we log is not what the game uses (e.g. the game reads its clock at uneven moments within a frame, or interpolates camera/character on its own fixed tick), or the headset-timed clock itself (Hobbit-only; Harry Potter never had it and played smooth after BUG-008) is the cause.
Next rung: A/B the game clock. New VR Options row "Game Clock Headset/Even" (vr.headset_clock; page 2, replacing Reset All there - Reset All stays in the hold-View list). Even = Harry Potter's clock. If Even is smooth, the headset clock is the culprit and becomes default-off. If both judder, next diagnostic is logging the clock values the game actually reads inside each frame.
From the user: one short A/B in the headset (no capture needed).

### D-023 — No blue ring under the played character
Date: 2026-12-22  Stage: 2
User: "can we remove the blue character selected icon that shows at the feet of the current in play character". Chose: hud.hide_player_marker (default on), src/render/player_marker.*: leaves out the draws of the one pixel shader that has both blobShadow_tex and g_BlobShadows_FS. The character shadows use another shader and stay.
Not checked: whether a second player's ring uses the same shader (it would go too).

### D-024 — The view never tilts with the game's camera
Date: 2026-12-22  Stage: 2
Chose: drop the tilt between the frame's first camera and the scene's (play.ignore_camera_tilt, BUG-029); a turn sideways is kept. Reason: a world that tips without the head moving is a known cause of nausea. Cost: looking up or down with the stick no longer does anything visible in 3D; the player looks with the head.

### D-025 — Stages 3 to 9 and 10 share one playtest
Date: 2026-12-23  Stage: 3-10
User, asked for one more long session: "no need for that, let's move on". Stage 2 passed. Stages 3-9 came with the Harry Potter port and have been in use for days, so what was never checked goes into one PLAYTEST-10 together with the installer.
BUG-015 stays open without a dedicated test.

### D-026 — What a new player gets
Date: 2026-12-23  Stage: 10
Chose: vr.headset_clock and vr.pair_same_moment now default to off. The user saw no difference either way, and every smooth session ran with both off, so the shipped setup is the tested one. Personal choices (3D Movie, HUD distance and size, View Box 3.00) stay at Harry Potter's defaults.
VR Options: the test rows "Eyes Same Moment" and "Flat Gameplay Test" are gone (still in lhobvr.ini; Reset To Defaults also resets them); Reset To Defaults is back on page 2, as in Harry Potter. Going back from page 2 now lands on "HUD And Controls".
Version 0.9.0. Published 2026-12-23 as a pre-release (tag v0.9.0) at the user's request ("push the install file"), before PLAYTEST-10 was finished; the release text says so.

### D-027 — Running on the Steam Frame itself: measure first
Date: 2026-12-31  Stage: after 10
User asked for a Steam Frame native version, as fast as possible. Chose: run the Windows game on the headset through Proton and FEX, in steps F0-F4 (docs/STANDALONE_FRAME.md). Rejected: a real ARM version of the game, there is no source code. First the plain game on the headset (F0), because its speed decides whether the rest is worth building.

### D-028 — Steam Frame itself: the second eye made from depth
Date: 2027-01-01  Stage: 2
Chose: vr.second_eye = from_depth on the headset, asked and agreed ("Yes"). Default stays "drawn"; the PC version is unchanged.
Rejected: replaying the draw calls for the second eye (exact, but saves only part of the processor work, and large).
Cost: a reprojection-type picture for one eye: faults beside near things, and on see-through things. Evidence in STANDALONE_FRAME.md.

### D-029 - Cinema Mode: the whole game on the cinema screen
Date: 2027-01-01  Stage: after 10
User asked: "can we offer a Vr mode to play the game in the style of the cinema view, with an option to switch 3D on it off".
Chose: `play.cinema` (default off) and `play.cinema_3d` (default on), both in VR Options and live. 3D uses the existing 3D movie screen: two cameras side by side, the player at the depth of the screen; the HUD lies on the screen itself. It works with the second eye drawn by the game or made from depth. Flat draws one picture, as cutscenes do. Cutscenes keep their own 3D setting.
User, in the headset (3D): "Looks good other than the screen ratio is wrong when playing in the 3D cinema mode, it should be 16x9." The headset's game picture is 4:3 (vr.render_resolution = 4x3) and the screen took its shape.
Then: `play.cinema_wide` (default on). The game's camera sees 16:9, squeezed into the 4:3 picture, and each picture carries the shape it is to be shown at (host patch 0030). No extra drawing; about 25% less fine across than up and down. The HUD is laid out for 4:3 and keeps its shape in the middle of the screen, in flat cinema mode too. Cost: prompts the game puts beside a thing in the world are off sideways, more towards the edges. Pause menu and cutscenes stay 4:3, as the game draws them.
Confirmed in the headset 2027-01-01: "Screen ratio is fixed". Seen in 3D; flat was not reported on.
