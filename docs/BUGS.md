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
