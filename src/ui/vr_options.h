#pragma once
// VR Options (Harry Potter's D-038 rows, The Hobbit's D-017 door): the VR
// settings a player changes most, adjusted with the controller while playing.
// Two doors: a "VR Options" line in the game's pause menu (after Options;
// the rows then show in the pause menu), and holding View/Back for a second
// anywhere (the mod draws the rows itself). Flag: ui.vr_options.
#include <windows.h>
#include <xinput.h>
#include <d3d9.h>

namespace lhobvr::vr_options {
// Hooks the pause menu (build 475949 only; checks the code first).
bool Install();
bool Open();
// From the XInput hook, after every input source is merged: opens/closes the
// rows and takes the buttons they use away from the game while they show.
void FilterPad(XINPUT_GAMEPAD& pad);
// At Present, before the eye copy: draws the rows on the back buffer.
void OnPresent(IDirect3DDevice9* dev);
}  // namespace lhobvr::vr_options
