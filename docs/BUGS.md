# Bug log

Severity: 1 = crash, hard lock or nausea; 2 = feature broken; 3 = wrong with a workaround; 4 = polish or speed note.
A bug stays open until a playtest verifies the fix. State a hypothesis before fixing; after three failed fixes, stop and ask for a fresh capture.

Format: `### BUG-NNN: title`, then Status, Severity, Stage, Reported, Repro, Expected, Actual, Evidence, Hypothesis, Fix, Verified.

### BUG-001: the marker square is invisible
Status: verified (PLAYTEST-0, second try, 2026-12-20) | Severity: 2 | Stage: 0 | Reported: PLAYTEST-0, first try, 2026-12-20
Repro: start the game with default settings. Expected: blinking green square, top left. Actual: none.
Evidence: the log counted every square as drawn (`markers=509`), but a picture taken after drawing showed none.
Cause: the square was drawn with Direct3D's Clear, which is cut off by the game's viewport (letterbox) and scissor. The stand-in game had neither, and Claude had not looked at the square in the real game.
First fix: open the viewport. Not enough: still invisible in the real game. A scissor in the stand-in game hid it in the same way.
Fix: fill the finished picture directly (ColorFill). Seen in pictures from the real game, full screen: logos, title, gameplay, both blink colours.
Lesson: "the call succeeded" is not "it can be seen". The stand-in game now has a letterbox and a scissor, and `tools/shot.ps1 -Marked` takes the picture as the player sees it.

### BUG-002: the test tools' save check compared nothing
Status: fixed | Severity: 3 | Stage: 0 | Reported: Claude, 2026-12-20
The check listed no files, so it always said "unchanged". Copies made before and after those test runs are identical, so no harm was done. It now stops with an error when it finds no saves, and says how many it compared.

## Watch list: what cost time in Harry Potter
- Markers and HUD pieces at a different depth in each eye.
- Cutscene detection slow or wrong in either direction.
- The game pausing when another window takes the front.
- Blur effects using the other eye's camera from the frame before.
- Uneven game time between the two eyes' frames (caused a crash and ghosting).
- Moving pictures inside the world changing with the head.
- Loading stutter from texture uploads and a hidden 60 fps cap.
- Settings left changed after uninstalling.

### BUG-003: uneven motion on the flat screen
Status: fixed, waiting for the user to see it | Severity: 3 | Stage: 1 | Reported: PLAYTEST-1, 2026-12-20
Repro: start the game on a 60 Hz screen with its own vsync setting on (`VerticalSync 1`).
Evidence: the log shows the device created with vsync off (`interval=0x80000000`) and about 72 pictures a second (13.9 ms each), not 60. At 17:40 the game reset to vsync on (steady 16.7 ms), and at 17:41:50 back to off. The Stage 0 logs (11:33, 16:06) start the same way.
Cause: the game's own start-up, not the mod. 72 pictures on 60 screen refreshes means some pictures are shown twice and some never: uneven motion (and tearing).
Fix: new setting `render.flat_vsync` (default "on") keeps vsync on whenever the game asks for it off; "game" leaves the game's choice. `render.no_vsync` still wins for speed tests and VR. Three new stand-in game checks pass. Not yet checked in the real game: SteamVR was running, so Claude did not start the game.

