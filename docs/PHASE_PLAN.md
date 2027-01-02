# Phase plan

## Status: LEGO The Hobbit VR, 2027-01-01
Mode: agentic | Gate: hard | Stages 0-2 passed; Stages 3-9 built (Harry Potter port) and played with; Stage 10 built, PLAYTEST-10 waiting on you

✅ Done   3D picture, game-camera view, controllers, cinema screen, map and campsite screens, character dial, aiming depth, water, level view, no blue ring · Cinema Mode in 3D on a 16:9 screen (D-029) · the mod on the Steam Frame itself, playable and with steadier movement ("a lot better")
🔧 Built, needs your check (PLAYTEST-10)   Installer · hand swap · Free Camera · the tidied VR Options and its reset · snapshot button · clean quit · Cinema Mode flat
🚧 In progress   Nothing
✅ Published   Version 0.9.1, as a pre-release on GitHub (2026-12-26; 0.9.0 on 2026-12-23). Cinema Mode and the Steam Frame work are in the source, not in a release
❌ Won't be in this version   First-person view, physics hands, body tracking (Q-004) · the DX11 version (D-001) · split-screen co-op in 3D (Q-005) · Harry Potter pieces with nothing to fix here (D-019)
❓ Need from you   PLAYTEST-10
🐞 Open bugs   BUG-015 (judder when SteamVR loses its reserve picture; a black blink repairs it, 7 of 7 on 2026-12-26/27; vr.side_events should prevent one more kind, needs a normal play session on the Steam Frame; the 2026-12-27 15:03 session was on a Pimax Dream Air and does not count) · BUG-004 (sev-3) · BUG-006 (sev-4) · BUG-030 bow glow, BUG-031 minimap, BUG-032 snapshot button, BUG-033 black bars: fixed, in PLAYTEST-10 · BUG-005, 007, 008, 010, 012-014 fixed, to be closed with PLAYTEST-10
▶ Next   You: decide on a new release; PLAYTEST-10 is still open. Me: an easy way to install on the Steam Frame itself (F4, docs/STANDALONE_FRAME.md).

---

Every stage ends at a hard gate: no-headset checks, then a playtest under 15 items, then wait. Expect many sessions: each stage can take several rounds, as it did for Harry Potter.

### Before Stage 0
- [x] Build tools from Harry Potter present (Git, CMake, Visual Studio Build Tools)
- [x] SteamVR is the active OpenXR runtime
- [x] Game starts flat
- [x] Fingerprints of all game files, copy of the exe, backup of settings and of the two Steam cloud saves
- [x] Steam update setting (Q-003): only update on launch, set by the user 2026-12-20

### Stage 0: get in, stay safe, measure speed
Goal: our `d3d9.dll` loads, logs, shows a marker, and steps aside on request; and we know whether the game is fast enough.
Answers: the game runs with the render thread off, at about the same speed. No hidden frame cap was met (up to 1,300 pictures a second on the logos).
- [x] Proxy loads; marker visible; the game plays the same flat (PLAYTEST-0, second try)
- [x] Safe mode in the real game, config checks, refusal of unknown game versions (stand-in game), uninstall back to stock
- [x] **Speed check** at 3840x2160, vsync off. Target 144 pictures a second (two eyes at 72 Hz). Walking around Dale: 215-321 with the render thread on, 229-331 with it off. See TARGET_PROFILE for limits of this test
Gate: PLAYTEST-0, flat, no headset.

### Stage 1: own the camera
#### Stage 1 brief
Goal: the mod can change the game's view, and knows where the active character is.
Hypotheses: H1 the Harry Potter function that turns a camera into a view exists here too (same engine). H2 the character's position is held at a fixed place in the game's data, as in Harry Potter.
Plan: byte search for H1 → hook → lift the camera in a test and look at pictures → list the frame's cameras → memory search around the character → draw a marker at the found point.
Verify: pictures taken by Claude; PLAYTEST-1 (the game plays the same, flat).
Result: H1 true (exe+0x112170), but the function also turns lights around, so only camera records are changed (D-008). H2 true (exe+0x10C2310).

- [x] Find the function that turns the game camera into a view; move the camera visibly (`camera.debug_raise`, pictures, 2026-12-20)
- [x] Tell the main camera from HUD cameras and non-camera calls (call site + HUD rule). Second-player cameras: not met yet (split screen is later)
- [x] Find the active character's position (exe+0x10C2310; follows a character switch)
- [x] List every camera take-over met on the way: logos, menus and loading build few or no camera records; gameplay. Cutscenes, split screen, mounts and the hub not reached by Claude's test runs (PLAYTEST-1 item 3 covers a cutscene)
Gate: PLAYTEST-1, flat.

### Stage 2: 3D picture in the headset
#### Stage 2 brief
Goal: the game in 3D in the headset, seen from the game camera with full head tracking (the default design, D-002); menus and loading on a flat screen.
Unknowns: where The Hobbit keeps the lens the game draws with; whether the game's drawing thread lets each picture be tied to one eye; whether it keeps drawing when its window is not in front.
Hypotheses: H1 as in Harry Potter, the lens is a field-of-view and a width/height number in the camera record, read right after BuildView. H2 with the drawing thread on, cameras are built one frame ahead of the picture, so the eyes would be mixed up: turn it off in VR. H3 in a window (VR runs windowed) the game keeps drawing.
Plan: port Harry Potter's bridge, 64-bit headset program (with its 12 patches), D3D9Ex sharing, even game clock and game-settings code; a slim new `stereo_view` for the game-camera view; read the code after BuildView to find the lens; check with a pretend headset (`dev.fake_headset`).
Verify: unit checks, the stand-in game, a pretend-headset run with pictures; PLAYTEST-2.
Result (Claude, 2026-12-20): H1 true, at record +0x340 (vertical FOV) and +0x348 (height/width), read from the running game's code; setting them widened the picture as expected. H2 handled: `render.render_thread = off_in_vr` (default) and a check that cameras and pictures come from the same thread (they do). H3 true: the game kept drawing 66-144 pictures a second while another window was in front. Pretend headset in the Erebor hub: 144 pictures a second (two eyes at 72), 0-1 missed headset frames per 10 s, eyes 64 mm apart, 2,626 MB address space free, the picture fills 3936x2216 with no black bars, turning the pretend head 40 degrees turned the view and the world was drawn there too.

- [x] Keep the game drawing when its window is not in front (Claude's run: it kept drawing in a window; your headset test confirms)
- [x] Bridge, host, left and right eye pairs, headset lens, GPU-only sharing, even game clock (pretend headset)
- [x] Blur, depth of field and speed blur off in VR (they blend in the previous frame, which is the other eye); other effects to check in both eyes: PLAYTEST-2 item 9
- [ ] World size believable (PLAYTEST-2 item 7); memory stays safely under the 32-bit limit (2,626 MB free in Claude's run)
Gate: PLAYTEST-2, the first headset test. Nausea warning first. **Passed 2026-12-23** ("done, all fixed", then "let's move on").

### Port everything from Harry Potter (D-013, the user's direction 2026-12-20)
Every Harry Potter part The Hobbit lacks, in this order. "Re-find" means it uses Harry Potter's memory addresses, which must be found again in The Hobbit (read from the running game, as for the lens).
- [x] Controllers as a gamepad, recentre, hand swap, input log (BUG-007)
- [x] (built 2026-12-20, fake-headset checked; headset test pending) Views: table-top + game-camera view, view box fade, free camera, Return To Play Area (`tabletop`, `view_align`, `vignette`, `osd`): replaces Stage 2's slimmer `stereo_view`; 1 address to re-find
- [x] (built 2026-12-20, fake-headset checked; headset test pending) Cutscenes on a flat screen, cutscene fast-forward (`cutscene_ff`)
- [x] (built 2026-12-20, fake-headset checked; headset test pending) HUD panel (`hud_panel`): no addresses needed - found by the final filter shader (D-016)
- [x] (built 2026-12-21, fake-headset checked; headset test pending) VR Options (`ui.vr_options`): a "VR Options" line in the game's pause menu after Options (D-018), or hold View 1 s anywhere (D-017)
- [x] (2026-12-21) VR Options in the game's pause menu: built as above (D-018), in the game's own font; `game_font` (the font for the Return To Play Area message) not ported, the mod's own letters are used (D-017)
- [x] (built 2026-12-21, fake-headset checked; headset test pending) Loading cap (`perf.no_loading_cap`): the game's 60 fps cap on startup screens and while loading is skipped (D-019)
- [x] (2026-12-21) Stutter probes `sleep_watch` and `hitch_probe` ported (`diagnostics.hitch_probe`); no runtime shader compiles in The Hobbit, so `shader_pairs` / `shader_rules` have nothing to fix; motion blur already off by the game's own switch (D-012), so `motion_blur` not needed; `recon`, `ctab`, `watch`, `ex_survey` (camera-finding and sizing tools, that work is done) and `target_ring` (Harry Potter's spell rings) not ported (D-019)
- Not ported: `portraits` (Hogwarts' moving paintings) and `collision_guard` (a fix for one Harry Potter crash); only if The Hobbit shows the same problem.

### Stage 3: controllers
- [~] (built with the port) Steam Frame controllers as a gamepad, hand swap, rumble, menu mode
Gate: PLAYTEST-10 (one check for Stages 3-10, D-025).

### Stage 4: comfort and view
- [~] (built with the port) Game-camera view by default, view box fade, recentre, Return To Play Area
- [~] (built with the port) Camera take-overs go to the flat screen
Gate: PLAYTEST-10 (one check for Stages 3-10, D-025).

### Stage 5T: table-top option
- [~] (built with the port) World as a model in front of you; height, turn and size in VR
Gate: PLAYTEST-10 (one check for Stages 3-10, D-025). (Stages 6 and 7 of the standard plan, weapons and body tracking, are not used: D-003.)

### Stage 8: HUD and cutscenes
- [~] (built with the port) HUD panel that follows your gaze; markers at the right depth in both eyes
- [~] (built with the port) Cutscenes on a screen, flat or 3D movie with strength; hold A to fast-forward; quick switch both ways
Gate: PLAYTEST-10 (one check for Stages 3-10, D-025).

### Stage 9: VR Options in the pause menu
- [~] (built with the port) Every player setting, live, with reset to standard
Gate: PLAYTEST-10 (one check for Stages 3-10, D-025).

### Stage 10: sweep and package
- [~] (built 2026-12-23) Installer, uninstaller, guide: `tools/package.ps1` makes `dist/LegoHobbitVR-<version>.zip`. Tested on a copy of the game folder: wrong game version and another mod's d3d9.dll are refused, uninstall leaves only the game and puts pcconfig.txt back
- [~] (built 2026-12-23) Snapshot button (`input.snapshot_button`), missed in the port
- [ ] Opening hour, either hand
Gate: PLAYTEST-10, then the user decides about publishing.
