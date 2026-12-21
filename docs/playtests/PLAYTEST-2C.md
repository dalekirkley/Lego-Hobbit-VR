# PLAYTEST-2C: does starting from the PC fix the frame rate and the curved screen?

**Time:** about 5 minutes. **Headset:** yes, seated, controllers on.
**Why:** in PLAYTEST-2B, Steam streamed the game to the Steam Frame as a flat game. It copied every full-size frame onto its own curved screen (BUG-010), which slowed everything down (BUG-009) and held the controllers during the intro (BUG-011). Your smooth runs on Dec 20 didn't do this, probably because the game was started differently. This test checks that guess. Nothing in the mod has changed. Only the picture sharpness has been set back to 1.0, after it went to 1.5 in the last test.

> **Comfort:** stop at the first sign of feeling **warm, sweaty, or dizzy**. Don't push through it. Take the headset off and wait an hour.

| # | Do this | You should see | Result |
|---|---|---|---|
| 1 | With the headset **off**, start **LEGO The Hobbit** from Steam **on the PC** (click Play in the desktop Steam window). Then put the headset on. | The flat screen with the logos. | |
| 2 | Look around for a **curved** second screen. | **No** curved screen, just the mod's flat screen. | |
| 3 | Press **A** to get past the title. | The controllers work straight away. | |
| 4 | Load slot 3 and play for a minute. | Smooth movement, no juddering. | |
| 5 | Quit through Pause → Quit Game. | No crash. | |

When you're done, reply "PLAYTEST-2C done", with yes/no for items 2, 3 and 4.

## Results
2026-12-21, 12:16-12:21, started from Steam on the PC.
- Item 2: no curved screen (your words: "the second screen issue is fixed"). Steam grabbed only a 100x30 picture this time.
- Frame rate: the game ran at 72-180 frames a second (it was 25-44 in PLAYTEST-2B).
- Item 3: the intro couldn't be skipped. The log shows the presses arriving. The game itself ignores the controller in the opening intro, and hold-A leaves it out on purpose (BUG-011).
- Item 4: "lots of frame rate judder, and dropping back to flat screen" → BUG-012, a split-second cutscene ↔ play flicker (481 times), fix built.
