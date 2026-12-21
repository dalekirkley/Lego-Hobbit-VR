#pragma once

// Developer tool for finding game values (Stage 1: the active character's
// position). Reads only; never writes game memory. Driven by trigger files in
// the game folder, checked from Present:
//   lhobvr_memscan   text "x y z r": list every place in the exe's data
//                    section holding three floats within r of (x, y z);
//                    empty file: use the camera target point (see camera_hook)
//   lhobvr_memwatch  log the current values at the places found by the last scan
struct IDirect3DDevice9;

namespace lhobvr::mem_scan {

//   lhobvr_markaddr  text "0x10C2310": every frame, draw a magenta square where
//                    the three floats at exe+0x10C2310 land in the picture
//                    (empty file: stop). Proves a found position is right.
void OnPresent();
void DrawPointMarker(IDirect3DDevice9* dev);

}  // namespace lhobvr::mem_scan
