# Phase plan

## Status: LEGO The Hobbit VR, 2026-12-20
Mode: agentic | Gate: hard | Setup finished, Stage 0 of 10 not started

✅ Done   Game checked on this PC · search for existing mods · reuse map · project folder
🔧 Built, not yet tested   Nothing: no mod code exists yet
🚧 In progress   Nothing: waiting for your agreement
⬜ Not started   Mod loading in the game · camera · 3D picture · controllers · comfort · HUD panel · cutscene screen · VR Options · installer
❌ Won't be in this version   First-person view, physics hands, body tracking (your choice for Harry Potter, assumed here: Q-004) · the DX11 version (it crashes, D-001) · split-screen co-op in 3D (later, Q-005)
❓ Need from you   Q-001 agree the approach · Q-002 GitHub repo link (needed only for uploading)
🐞 Open bugs   None
▶ Next   You: agree the approach. Me: Stage 0.

---

Every stage ends at a hard gate: no-headset checks, then a playtest under 15 items, then wait. Expect many sessions: each stage can take several rounds, as it did for Harry Potter.

### Before Stage 0
- [x] Build tools from Harry Potter present (Git, CMake, Visual Studio Build Tools)
- [x] SteamVR is the active OpenXR runtime
- [x] Game starts flat
- [ ] Fingerprints of all game files, copy of the exe, backup of settings (and of saves once one exists)
- [ ] Steam update setting (Q-003)

### Stage 0: get in, stay safe, measure speed
Goal: our `d3d9.dll` loads, logs, shows a marker, and steps aside on request; and we know whether the game is fast enough.
Unknowns: does anything rely on the render thread? Is there a hidden frame cap?
- [ ] Proxy loads; marker visible; the game plays the same flat
- [ ] Safe mode, config checks, refusal of unknown game versions, uninstall back to stock
- [ ] **Speed check:** vsync off, headset-size picture, render thread on and off. Target 144 pictures a second (two eyes at 72 Hz). If it falls short: lower picture size, then cheaper effects, then a decision with the user
Gate: PLAYTEST-0, flat, no headset.

### Stage 1: own the camera
- [ ] Find the function that turns the game camera into a view; move the camera visibly
- [ ] Tell the main camera from HUD, portrait, reflection and second-player cameras
- [ ] Find the active character's position (for the table view)
- [ ] List every camera take-over met on the way
Gate: PLAYTEST-1, flat.

### Stage 2: 3D picture in the headset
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
