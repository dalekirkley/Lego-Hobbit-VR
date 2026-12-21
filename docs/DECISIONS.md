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
