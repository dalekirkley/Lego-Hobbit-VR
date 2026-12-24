# Target profile

States: **seen** = observed on this PC (file contents, or the running game); **read** = taken from the program file, not yet seen at work; **assumed** = a guess or web claim. "Confirmed" is reserved for hooks the game visibly reacted to. There are none yet.

## Game (2026-12-20)
| Item | Value | State |
|---|---|---|
| Release | LEGO The Hobbit, Steam app **285160**, depot 285161, build **475949** | seen (Steam manifest) |
| Folder | `E:\SteamLibrary\steamapps\common\LEGO - The Hobbit\`, 14 files, 8.9 GB | seen |
| Program Steam starts | `LEGOHobbit.exe`, 30,191,408 bytes, file version 1.0.0.29933950, built 2014-10-13 | seen running |
| Its SHA-256 | `072E25E2C0BE8619D92ACD4AE14319164D2EE1CDB1425A295EC2E0F6E2F5C998` | seen |
| Second program | `LEGOHobbit_DX11.exe`, 38,323,504 bytes, 64-bit, SHA-256 `A7A8956E73007E7F04302EEF63C97BA8ADF832F7E82FF53770C2A4FD4DD084A0` | seen, crashes (below) |
| Data | `GAME.DAT`, `GAME0`-`GAME3.DAT` (TT Games archives), 4-byte `DLC1`-`DLC4` markers | seen |
| Other mods | None: no extra DLLs or loaders in the folder | seen |
| Steam updates | `AutoUpdateBehavior` 0 ("always keep updated") | seen, see Q-003 |
| Online / anti-cheat | None found in imports or files; offline plus local co-op | read / assumed |

## Program
| Item | Value | State |
|---|---|---|
| Bitness | **32-bit** (x86), can use up to 4 GB | seen |
| Graphics | **Direct3D 9**: imports only `Direct3DCreate9` (not Ex); `d3d9.dll`, `d3dx9_43.dll`, `D3DCOMPILER_43.dll` and NVIDIA's D3D9 driver loaded while running; no D3D11 loaded | seen |
| Address | Preferred base 0x400000, but **ASLR is on**: the program can load elsewhere. Every address must be stored as an offset from the module base (Harry Potter's was fixed) | read |
| DRM | No SteamStub wrapper: `.text` is readable (entropy 6.6), no `.bind` section. Steamworks is used (`steam_api.dll`, `SteamAPI_RestartAppIfNecessary`): the game needs Steam and ownership. We leave that alone | read |
| Type names | ~6,770 C++ class names are in the file (`CameraManager`, `LegoCutscenePlayer`, `LegoSplitScreen`, ...), which Harry Potter did not give us | read |
| Input | `XINPUT1_3.dll` (functions 2, 3, 4: get state, set state/rumble, capabilities) and `DINPUT8.dll`. `xinput1_4.dll` also loads (by Steam's overlay, presumably) | seen loaded; use is read |
| Sound | XAudio2 | seen loaded |
| Shaders | Same names as Harry Potter: `vs_view`, `vs_viewProj`, `vs_prevView`, `vs_prevViewProj`; compiled at run time into `CachedShaders\` | read |
| Render thread | `AllowRenderThread` 1 or 0: the game runs either way at about the same speed | seen |
| Start options | `-Windowed` gives a window | seen (title bar window found) |
| Other options | `-WindowPos` | read |

## Settings and saves
| Item | Value | State |
|---|---|---|
| Folder | `%APPDATA%\Warner Bros. Interactive Entertainment\LEGO The Hobbit\` | seen |
| Settings | `pcconfig.txt` (created at first start). Same style as Harry Potter: `ScreenWidth/Height`, `VerticalSync`, `DoFEnabled`, `MotionBlurEnabled`, `SpeedBlurEnabled`, `LensFilterEnabled`, `RingEffectEnabled`, `SSAOEnabled`, `EdgeAAEnabled`, `VibrationP1/P2` (on), `AllowNVIDIAStereo`, `AllowRenderThread` | seen |
| Defaults | 1024x768, 60 Hz, vsync on, all blur effects on | seen |
| Saves | Steam cloud storage: `userdata\<account>\285160\remote\savedgames\slotN\game1.savegamedata`, 262,164 bytes each. Slots 1 and 2 are in use, both 100%; 3 and 4 are empty | seen |
| Cloud | The game reads and writes saves through `SteamRemoteStorage` (interface version 006). Loading a slot makes it the autosave slot; New Game offers the first empty one | seen |
| Risk | One Steam user reports saves become unreadable when switching DirectX versions ([thread](https://steamcommunity.com/app/285160/discussions/0/1779388024823749832)). We never switch | assumed |

## The DX11 program: tested and ruled out
- It is 64-bit and loads `d3d11.dll`, `dxgi.dll` and NVIDIA's D3D11 driver (seen).
- Started on its own, it hands over to Steam, which starts the D3D9 program instead. For this test only, Steam's developer variable `SteamAppId=285160` was set for the one process. Steam was running and its ownership check stayed in place.
- It then crashed about 8 seconds in on every logged run: access violation at offset 0x286AE0, three times, twice with `-Windowed` and once without. An earlier run was also gone before it could be inspected. The D3D9 program ran both times it was started.
- File lists of all five archives: 11 names contain `dx11` (character icon sheets). No level, model or shader data does; those are all `_nxg` + `.pc_shaders`. Missing data is the likely cause of the crash, not proven.

## PC and headset
Windows 11; RTX 4090; 32 GB RAM; Steam Frame with its controllers over the wireless adapter, SteamVR, 72 Hz; also a Pimax Dream Air SLAM. Active OpenXR runtime (the VR software apps talk to): SteamVR for 64-bit and 32-bit (seen in the registry 2026-12-20). Seated, left-handed default.

## Speed and behaviour with the mod loaded (Stage 0, 2026-12-20)
Same 45-second walk in Dale from the copy of slot 1, 3840x2160 window, vsync off, one run each. Figures are the 5-second averages.
| Render thread | Standing | Walking | Slowest 1% of pictures, worst 5 s | Graphics card time |
|---|---|---|---|---|
| on | 420-428 a second | 215-321 a second | 8.0 ms | 0.8-2.3 ms |
| off | 416-421 a second | 229-331 a second | 7.1 ms | 0.9-2.0 ms |

- Target: 144 a second, or 6.9 ms each. The averages clear it; the slowest 1% just miss it in the busiest spots.
- The processor is the limit, not the graphics card, so a smaller picture would help little.
- Limits: one outdoor place, no big fight, and none of the cost of sending pictures to the headset. Measure again in Stage 2.
- Free address space in the world: about 2,700 MB (32-bit program).
- On a 16:9 screen the game draws a wide picture with black bars (1280x540 of 1280x720), in gameplay too: a 16:9 view squashed into a 2.37:1 strip (see Hook points). Stage 2 needs the full height.
- **The game stops drawing when another window is in front.**

## Places the camera may be taken over
From class names in the program (read) and general knowledge of the game (assumed):
- Cutscenes, including two-camera cutscenes and video ones (`LegoCutscenePlayer`, `CutsceneDualCameraManager`, `LegoCutsceneFmvAudioCallbacks`).
- Split screen for two players, dynamic or fixed (`SplitScreenDynamicCoopState`, ...). Two game cameras at once is new work compared with Harry Potter.
- Camera rails and zones (`CameraRailSpline`, `CameraZoneSystem`); LEGO instruction building (`InstructionBuildCameraSpline`); giant characters (`GiantCameraAbility`).
- The One Ring's screen effect (`RingEffectEnabled`), camera shake (`LegoAnimTriggerCameraShake`).
- Open-world Middle-earth hub, mounts, barrel ride, smithing (assumed).

## Hook points
Each is added with how it was found, and marked confirmed only once the game visibly reacts. Addresses are offsets from the exe's base (it moves every run). Build 475949.

| What | Where | How found | Status |
|---|---|---|---|
| `BuildView(float outView[16], const float camWorld[16])`, cdecl: turns a world matrix (rows right, up, forward, position; Y is up) into a view matrix | exe+0x112170. Same 16 opening bytes as Harry Potter's BuildView, so the engine is the same. Hooked with MinHook after checking those bytes | Byte search for Harry Potter's function, 2026-12-20 | **confirmed** 2026-12-20: `camera.debug_raise` 3 and 0.6 lifted the gameplay view in Lake-town pictures; 0 put it back exactly. The game did not fight it |
| Camera records are built only from the call that returns to exe+0x1AA918 (`out` = record + 0x40). About 96 BuildView calls a frame in gameplay; 46 of them come from exe+0x182DF0, in place, at points scattered around the level (lights or effects: never change these). Others: exe+0x8235F5/0x823606 (main camera with axes swapped), exe+0x2ADE5C and exe+0x2A8EA8 (upright matrices near the character) | camdump, gameplay, 2026-12-20 | The mod checks at start that exe+0x1AA913 is a call to BuildView | confirmed by the lift test (only these calls are lifted) |
| HUD cameras: unrotated world matrix within 2 units of the origin (2 a frame in gameplay), as in Harry Potter | camdump | rule reused | assumed for menus and cutscenes |
| Camera record layout: +0x00 world, +0x40 view, +0x80/+0xC0 view x projection, +0x100/+0x140 projection. Gameplay projection: x scale 1.429, y scale 2.540 (vertical view 0.75 rad, height/width 0.5625), near 0.1 | Record dump, 2026-12-20 | read | **confirmed**: the point marker drawn with this lens lands on the character |
| The game's picture strip: viewport 3840x1620 at y=270 on 3840x2160 (set 14 times a frame). The 16:9 projection is drawn into this 2.37:1 strip, so the picture is squashed to 75% height; -1..1 maps to the strip | SetViewport log, 2026-12-20 | read | **confirmed** by the point marker (placing it on the full screen put it below the feet) |
| Lens inputs in each camera record: +0x340 vertical FOV (radians, 0.75 in gameplay), +0x348 height/width (0.5625), +0x34C near (0.1 or 0.25), +0x350 far (1000 or 5000). Right after BuildView the game builds the projection (+0x100) from them | Read the running game's code after exe+0x1AA918 (`tools/disasm.py`, runtime only), then the values in live records, 2026-12-20 | **confirmed** 2026-12-20: putting the headset's lens there widened the picture as expected (pretend headset run) |
| **Active character's position** (feet): 3 floats at exe+0x10C2310, repeated 17 times at 12-byte steps | memscan around the camera's look-at point, then walking: moved 0.95 with the character | **confirmed** 2026-12-20: a square drawn at that point stayed at Bilbo's feet while he walked, and at Gandalf's after a character switch |
| Correction, 2026-12-23: exe+0x10C2310 is the **camera's focus point**: it lags behind the character and shifts toward an aiming mark. The character itself: pointer at **exe+0x17DCED8**, position (3 floats, feet) at object+0x100; up to 10 party object pointers from exe+0x17DCBD8 | Compared both while walking, aiming and hanging from a hook | **confirmed** 2026-12-23: writing object+0x100 in a test game moved the character there |
| **Current camera block** exe+0x1696AC0: place in the world +0x00 (stays the flat game's in 3D), view +0x40 (the eye's in 3D), view x projection +0x80, projection +0x100. The place is read from about 168 spots in the code, so the mod does not change it there | Read live in 3D, 2026-12-23 | **confirmed** by the fix for BUG-035 |
| **Ribbon builder** (chains) exe+0xBF2510, cdecl, 17 values: projection, view, camera place, points, ... Corners are gathered in memory (pointer exe+0x177B4B4, bytes used exe+0x177B4B8) and drawn as triangles with no placement of their own | Memory watch on the chain's corners (`src/diagnostics/watch.cpp`, from Harry Potter), 2026-12-23 | **confirmed** 2026-12-23: with the matching camera place the chain moved back into the hand |
| **Pause menu** (immediate-mode, as in Harry Potter; only the title screen uses the newer scene UI): menu table at exe+0x132F654, 28-byte rows (id, init, draw, control); pause = id 2: draw exe+0x9A9040, control exe+0x9A8D00 (cdecl, arg = menu object, the pause one at exe+0x1798810). Every line goes through PrintLine(menu, text, alpha) exe+0x3E4530 (Harry Potter 0x62C5B0); "Options" is printed by the call returning to exe+0x9A9174. Menu fields: +0x0A cursor (int16), +0x0E first line, +0x12 last line (draw sets it from +0x9C at its end; the printer skips lines past it), +0x40/+0x48 chosen line, +0x70 A pressed this frame, +0x78 B pressed, +0x9C lines printed. Control finds the chosen entry by counting the draw's lines again. Text keys: `PCSTRING_*` strings in the exe, the line texts from a table at [exe+0x132FBA8] (+0x84 Resume, +0x88 Options) | Found from "Quit to Windows" (PCSTRING_QUITWINDOWS, cached at exe+0x17D6920) to the draw, then its table row; cursor fields by moving the cursor and diffing memory, 2026-12-21 | **confirmed** 2026-12-21: a "VR Options" line after Options shows, highlights, opens our rows; View Map, Options and Quit Game (asks "Quit Game?") still do what they say (D-018) |
| **Aiming mark** (bow): 2-triangle square on the HUD, 1.0 in front of the game camera, size 0.150-0.158, turning about 0.8 degrees per frame; world matrix in vertex constants c48-c51, view c4-c7, view x projection c0-c3 | Logging HUD draws while aiming, 2026-12-22 | **confirmed** 2026-12-22 (the mark moved to the wall) |
| **Ring under the played character**: the only pixel shader with both blobShadow_tex and g_BlobShadows_FS, colour in c113 (0.03 0.10 0.76) | Hiding shaders one by one, 2026-12-22 | **confirmed** 2026-12-22 (ring gone) |
| **Still water**: mirrored picture drawn from the scene camera turned over in the surface, set up right after that camera | Camera list at the Bree puddle, 2026-12-22 | **confirmed** 2026-12-22 (picture in the puddle changed) |
| **Map screen**: cHubMap object per player; shared map data pointer at exe+0x167BC20 (class table exe+0xE33B2C), maps at +0x1850/+0x1854 (class table exe+0xE227D4), +0xBC = 1 while open | Class names in the exe, then comparing memory with the map open and closed, 2026-12-22 | **confirmed** 2026-12-22: the view switches to the flat screen when the map opens and back when it closes (test game) |

Not checked yet: second player (split screen), cutscenes, mounts and the hub. Logos, menus and loading screens build few or no camera records.
