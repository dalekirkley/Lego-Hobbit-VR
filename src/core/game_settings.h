#pragma once
// Adjusts the game's own settings file (pcconfig.txt) for VR before the game
// reads it (Stage 2, after Harry Potter's game_settings): the picture size the
// headset wants (vr.render_resolution), the game's separate drawing thread off
// (render.render_thread), and the effects that blend in the previous frame -
// which in VR is the other eye - off (render.no_motion_blur, no_speed_blur,
// no_depth_of_field). The player's own values are kept in
// lhobvr-game-settings.txt and put back when a flag is turned off, the mod is
// switched off (features.vr_enabled = false) or safe mode is on.
// With dev.test_profile the test profile's own pcconfig.txt is used instead,
// so test runs never touch the player's file.
#include <windows.h>

namespace lhobvr::game_settings {

// From DllMain (the game reads pcconfig.txt before our normal start-up runs).
// Uses only plain Windows file calls, which are safe under the loader lock.
void ApplyEarly(HMODULE self);

// After the log is open: writes what ApplyEarly did.
void LogResult();

// The picture size the game was given for the headset (16:9). False when the
// game's own size is in use (vr.render_resolution = game, or the mod is off).
bool VrPictureSize(unsigned& w, unsigned& h);

// True inside LEGOHobbit.exe (false in the test programs).
bool InGame();

}  // namespace lhobvr::game_settings
