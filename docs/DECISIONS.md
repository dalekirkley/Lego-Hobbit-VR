# Decisions (append-only)

### D-001: Mod the normal D3D9 program, not the DX11 one
Date: 2026-12-20  Stage: setup. Proposed by Claude, **waiting for the user's agreement** (Q-001).
Chose: `LEGOHobbit.exe` (32-bit, Direct3D 9), the one Steam starts.
Rejected: `LEGOHobbit_DX11.exe` (64-bit). It crashed at the same place in every logged run, and the archives hold no DX11 level or shader data. See TARGET_PROFILE.
Cost: we keep the 32-bit memory limit and the two-program design. Gain: most of the Harry Potter mod carries over.

### D-002: Build path: reuse our Harry Potter mod and the fear-vr host
Date: 2026-12-20  Stage: setup. Proposed by Claude, **waiting for the user's agreement** (Q-001).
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
