# The mod running on the Steam Frame itself (no PC)

Asked 2026-12-31: "Can we create a Steam Frame native version of the mod and make it as efficient as possible to get the frame rate as fast as possible."
Status: F0 passed (2026-12-31): the plain game runs on the Steam Frame. Nothing built yet. Next is F1, which needs Developer Mode and a file connection.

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
2. Render only what the eye sees. Today the game draws 4408x2480 and each eye uses 2480x2480: 44% of the width is thrown away. A square picture at 1728x1728 is 27% of today's pixels.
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
