#pragma once
// BUG-015 test: two rows of moving bars drawn into the flat gameplay picture
// (table.gameplay_screen + table.motion_bars). Top row: the same step every
// picture. Bottom row: follows the game clock. Compared by eye with the scenery
// they show whether the fault is in the delivery, the clock or the game's motion.
struct IDirect3DDevice9;

namespace lhobvr::motion_bars {
void OnPresent(IDirect3DDevice9* dev);  // before the picture is copied for the headset
}
