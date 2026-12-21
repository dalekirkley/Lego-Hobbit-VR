# Phase plan

## Status: LEGO The Hobbit VR, 2026-12-20
Mode: agentic | Gate: hard | Stage 1 passed; Stage 2 (3D picture in the headset) next, not started

✅ Done   Game checked · reuse map · backups · Stage 0: mod loads, marker, safe mode, uninstall, speed (PLAYTEST-0 passed) · Stage 1: the mod holds the game camera and finds the active character (PLAYTEST-1 passed)
🔧 Built, not yet tested by you   Nothing
🚧 In progress   Nothing: Stage 2 waits for your go-ahead
⬜ Not started   3D picture · controllers · comfort · HUD panel · cutscene screen · VR Options · installer
❌ Won't be in this version   First-person view, physics hands, body tracking (your choice for Harry Potter, assumed here: Q-004) · the DX11 version (it crashes, D-001) · split-screen co-op in 3D (later, Q-005)
❓ Need from you   Q-002 GitHub repo link (only needed for uploading)
🐞 Open bugs   BUG-003 (uneven motion on the flat screen, sev-3): smooth in Claude's runs without SteamVR; needs one look from you with SteamVR closed
▶ Next   You: play a few minutes with SteamVR closed and say whether motion is smooth. Me: then Stage 2 on your go-ahead.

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
- [ ] Keep the game drawing when its window is not in front (it stops, seen in Stage 0)
- [ ] Bridge, host, left and right eye pairs, headset lens, GPU-only sharing, even game clock
- [ ] Blur, depth of field and lens effects checked in both eyes
- [ ] World size believable; memory stays safely under the 32-bit limit
Gate: PLAYTEST-2, the first headset test. Nausea warning first.

### Stage 3: controllers
- [ ] Steam Frame controllers as a gamepad, hand swap, rumble, menu mode
Gate: PLAYTEST-3.

### Stage 4: comfort and view
- [ ] Game-camera view by default, view box fade, recentre, Return To Play Area
- [ ] Camera take-overs go to the flat screen
Gate: PLAYTEST-4.

### Stage 5T: table-top option
- [ ] World as a model in front of you; height, turn and size in VR
Gate: PLAYTEST-5. (Stages 6 and 7 of the standard plan, weapons and body tracking, are not used: D-003.)

### Stage 8: HUD and cutscenes
- [ ] HUD panel that follows your gaze; markers at the right depth in both eyes
- [ ] Cutscenes on a screen, flat or 3D movie with strength; hold A to fast-forward; quick switch both ways
Gate: PLAYTEST-8.

### Stage 9: VR Options in the pause menu
- [ ] Every player setting, live, with reset to standard
Gate: PLAYTEST-9.

### Stage 10: sweep and package
- [ ] Opening hour, either hand; installer and uninstaller; guide
Gate: PLAYTEST-10, then the user decides about publishing.
