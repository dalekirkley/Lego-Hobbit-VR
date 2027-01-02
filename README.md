# LEGO The Hobbit VR

A work-in-progress mod that lets you play the 2014 PC release of *LEGO The Hobbit* (Steam, app 285160) in a VR headset. It's a fan project, not affiliated with the game's makers. No game files are included: you need your own copy from Steam.

This mod is 100% vibecoded: I tell Claude Code what I want, playtest it in the headset and direct the final experience, and AI does the rest. It builds on my [LEGO Harry Potter: Years 1-4 VR](https://github.com/dalekirkley/Lego-Harry-Potter-Years1-4-VR) mod, and uses the [VR Mod Vibecoding Wizard](https://github.com/bigbossafman/VR-Mod-Vibecoding-Wizard) skill.

There are three ways to see the game:

- **Game camera view** (the default): you sit where the game's own camera is and see the world in 3D around you. The camera moves as it does on a flat screen; your head can look and lean around it.
- **Free Camera**: the world is a LEGO model on a table in front of you, and you set its height, turn and size.
- **Cinema Mode** (new, not in the 0.9.1 download yet): you play on a big 16:9 screen in front of you, in 3D or flat.

You play with motion controllers that work as a gamepad. Cutscenes, menus, the map and scripted events play on a cinema screen in VR.

> **Stop at the first sign of feeling warm, sweaty or dizzy.** Don't push through: take the headset off and wait an hour.

## Status (January 2027)

Version 0.9.1 is an early version, still in its final headset check. **[Download it from the Releases page](https://github.com/dalekirkley/Lego-Hobbit-VR/releases).**

**Working, tested in the headset**
- Stereo 3D picture in the game camera view, with the view kept level.
- Motion controllers as a gamepad.
- Cutscenes, the map, map travel and changing the time of day on the cinema screen.
- The character dial holds still, and the aiming mark sits on its target.
- Reflections in water stay put when you move your head.
- No blue ring under the character you play.

**New since 0.9.1** (in the source code here, not in the download yet)
- Cinema Mode, with a switch for 3D. Tested in 3D on a Steam Frame.
- The mod running on the Steam Frame itself, without a PC: see [below](#on-the-steam-frame-itself-experimental).
- Fixed: hearts, portraits and minimap missing in VR when the game's picture is smaller than 1920x1080.

**Built, final check still to do**
- The installer and uninstaller.
- Free Camera, swapping hands and the latest VR Options menu.
- The snapshot button for bug reports.

**Won't be in this version**
- First-person view, physics hands and body tracking.
- The game's DX11 version.
- Split-screen for two players in 3D.

**Known problems**
- Movement can turn uneven after a long session. The mod usually corrects it by itself with a very short black blink.
- Looking up or down with the stick does nothing in 3D: look with your head.
- Cinema Mode on the Steam Frame itself: button prompts beside something near the edge of the screen can be a little off to the side, and the pause menu is 4:3.

## Requirements

- The Steam version of the game (DirectX 9, build 475949), run once without the mod.
- Windows 10 or 11, and SteamVR.
- A VR headset that supports SteamVR. Tested only on a Steam Frame with an NVIDIA RTX 4090.

## Install and uninstall

Get it from the [Releases page](https://github.com/dalekirkley/Lego-Hobbit-VR/releases):

1. Download `LegoHobbitVR-0.9.1.zip` (not "Source code") and extract all of it.
2. Double-click `Install.cmd`.
3. Start SteamVR, then start the game from Steam.

`Uninstall.cmd` removes the mod and puts the game's own settings back. Saved games are not touched.

## On the Steam Frame itself (experimental)

The mod also runs on the Steam Frame without a PC, through Steam's Proton. It is playable but much slower than on a PC: in the last play sessions it drew mostly 30 to 36 pictures a second, and 60 only at times.

There is no installer for this yet. It needs the current source code, the mod's files copied into the game folder on the headset by hand, and these lines in `lhobvr.ini`:

```ini
vr.render_resolution = 4x3
vr.second_eye = from_depth
vr.steamvr_fills_in = true
vr.publish_when_ready = true
vr.pair_reserve = true
vr.max_fps = 60
render.edge_aa = false
```

The second eye's picture is made from the first one, which saves a lot of work but leaves faint fringes beside things close to you. Measurements and details: [`docs/STANDALONE_FRAME.md`](docs/STANDALONE_FRAME.md).

## VR Options

Open them from the pause menu > **VR Options**, or hold View (Back) for one second anywhere. Left / right changes a value, A switches, B goes back.

| Option | Values (standard) | What it does |
|---|---|---|
| Supersampling | 0.5 to 2.5 (1.0) | Picture sharpness. Higher is harder on the graphics card |
| View Box | 1.00 to 5.00 (2.50) | How much you see around the game camera's own picture before it fades to black |
| Free Camera | Off / On (Off) | On: the world is a model on a table in front of you |
| Cinema Mode (after 0.9.1) | On / Off (Off) | Play the whole game on a 16:9 cinema screen in front of you |
| Cinema Mode 3D (after 0.9.1) | On / Off (On) | Real depth on that screen, or a flat picture |
| Cutscenes | Flat / 3D Movie (Flat) | Cutscenes and intros flat, or with real depth |
| 3D Strength | 0.1 to 1.5 (1.0) | How strong the 3D Movie depth is |
| Smooth Cutscenes | On / Off (On) | Even movement in cutscenes and the intro |
| HUD | On / Off (On) | The floating panel with studs, counters and prompts |
| HUD Distance | 0.6 to 4.0 metres (1.4) | How far away the panel floats |
| HUD Size | 0.4 to 4.0 metres (1.3) | How wide the panel is |
| Main Hand | Left / Right (Left) | Your main hand. The left stick always walks |
| Return To Play Area | On / Off (On) | Fades the view when you lean too far from your spot |
| Reset To Defaults | | Puts every line back to standard; asks once more first |

## VR buttons

| To do this | Press |
|---|---|
| Recentre the view | Press both sticks in for half a second |
| Swap your main hand | Hold both grips and both triggers for two seconds |
| Fast-forward a cutscene or the opening intro | Hold A |
| Open VR Options | Hold View (Back) for one second |
| Free Camera: height | Hold the left grip, right stick up / down |
| Free Camera: turn | Hold the left grip, right stick left / right |
| Free Camera: size | Hold the left grip, left stick up / down |
| Free Camera: reset all three | Hold the left grip, press the right stick in |
| Take a snapshot for a bug report | Hold the left grip, press the left stick in (about 85 MB each, in `lhobvr-logs`) |

Otherwise the controllers work as a gamepad.

## If something is wrong

- **Nothing in the headset:** start SteamVR before the game. Then check SteamVR: Settings > OpenXR > Set SteamVR as OpenXR runtime.
- **It stutters:** lower Supersampling.
- **Play flat without uninstalling:** make an empty file called `lhobvr_safe_mode.txt` in the game folder.
- **Report a bug:** open an [issue](https://github.com/dalekirkley/Lego-Hobbit-VR/issues) with `lhobvr.log` from the game folder. The log contains the game's folder path, so look it over first.

## How it works

The mod is a `d3d9.dll` placed next to the game. It hooks the game's Direct3D 9 drawing and its camera, and draws each frame for one eye in turn. A separate 64-bit helper program, `lhobvr-host.exe`, hands the pictures to the headset through OpenXR.

For developers: it builds with Visual Studio 2022 (C++) and CMake, and `tools\package.ps1` makes the zip. Every setting is in `lhobvr.ini` in the game folder; [`config/schema.json`](config/schema.json) lists them all. The plan, bug list and decision log are in [`docs/`](docs/); start with [`docs/PHASE_PLAN.md`](docs/PHASE_PLAN.md).

## Credits and licence

- The Direct3D 9 to OpenXR bridge is based on [F.E.A.R. VR](https://github.com/DR-89/fear-vr) by DR-89 (MIT License).
- It uses [MinHook](https://github.com/TsudaKageyu/minhook) and the [OpenXR SDK](https://github.com/KhronosGroup/OpenXR-SDK).
- Details are in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). The mod's own code is under the [MIT License](LICENSE).
