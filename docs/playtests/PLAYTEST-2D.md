# PLAYTEST-2D: is the judder gone?

**Time:** about 10 minutes. **Headset:** yes, seated, controllers on.
**What changed:** in PLAYTEST-2C the mod kept mistaking moments of play for a cutscene, for a split second each, 481 times in five minutes. Each time it flashed the flat screen, which looked like judder (BUG-012). Now a cutscene has to last a quarter of a second before the flat screen comes up.
**Already checked by Claude without you:** two minutes in a level with a pretend headset: no false cutscenes, a steady 144 frames a second, your real saves unchanged. What this couldn't check: walking around (the test tool can't move the stick) and a real story cutscene.

> **Comfort:** stop at the first sign of feeling **warm, sweaty, or dizzy**. Don't push through it. Take the headset off and wait an hour.

| # | Do this | You should see | Result |
|---|---|---|---|
| 1 | With the headset **off**, start **LEGO The Hobbit** from Steam **on the PC**. Then put the headset on. | The flat screen with the logos. No curved screen. | |
| 2 | Get past the title and load **slot 3**. (The intro can't be skipped; that's the game's own rule.) | The level loads. | |
| 3 | Walk around for two minutes, moving and turning. | Smooth 3D, **no flashes** of the flat screen, no judder. | |
| 4 | Play until a story cutscene starts. | It moves to the flat screen within about half a second, and back to 3D afterwards. | |
| 5 | Comfort check. | Tell me: fine / slightly off / uncomfortable. | |
| 6 | Quit through Pause → Quit Game. | No crash. | |

When you're done, reply "PLAYTEST-2D done", with your answers to items 3, 4 and 5.

## Results
2026-12-21, 12:56-12:57: "the dual screen thing is back, and it's worse, so I force quit the game". SteamVR was already running at launch, and Steam copied every 6608x3720 frame (supersampling 1.5, set by you in VR Options during PLAYTEST-2C) → BUG-010 reopened. Items 3-6 not reached; BUG-012 still untested.

2026-12-21 13:11 (Steam overlay off): "still bad". The overlay stayed loaded and copied every frame.
2026-12-21 13:14-13:17 (game window hidden): "performance is better overall, but frame pacing drops during play, intro and cutscenes, and sometimes flicking back to the cinema screen during play". No Steam frame copies (BUG-010 fixed). Flicks → BUG-012 fix 2 (centred bars only). Judder → BUG-013 (supersampling 1.5).
