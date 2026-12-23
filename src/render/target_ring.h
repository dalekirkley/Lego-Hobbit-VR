#pragma once
#include <d3d9.h>

// BUG-028 (flags render.target_ring_depth, render.target_ring_face_eye). Harry Potter's
// BUG-018 fix (target_ring, D-044/D-046 there), adapted.
// The game draws its aiming mark (the bow's turning cross) with the HUD: a flat square
// 1 unit in front of its own camera, at the spot of its flat screen where the target is
// seen. On the HUD panel in the headset that spot has nothing to do with the target.
// A HUD square of 2 triangles that has turned steadily for 6 frames is followed as an
// aiming mark (hearts and faces do not turn). The game finds the target's spot with its
// own camera, so the target lies on the line from that camera through the mark, whatever
// the head does. How far along it the target is, is measured on the graphics card: small
// invisible squares along the line are tested against the scene's depth just before the
// final filter, and the first hidden one marks the visible surface. The mark is then
// drawn there in each eye's picture instead of on the panel, enlarged to cover the same
// angle and turned to face the eye. The distance glides (~30 ms) and is held through
// short gaps; with no measurement yet the mark stays on the panel.
namespace lhobvr::target_ring {

struct Saved {
    float camera[36], world[16];
    DWORD z;
};

// Called by hud_panel, which owns the draw hooks:
void BeforeSceneDraw(IDirect3DDevice9* d);                // any draw before the HUD: notes the eye's camera (only while a mark is followed)
void BeforeFinalFilter(IDirect3DDevice9* d);              // the scene is finished: the depth tests
bool IsRing(IDirect3DDevice9* d, UINT primitives);        // a HUD draw: true = an aiming mark with its place known
void SetEye(IDirect3DDevice9* d, Saved& old);             // ...draw it between these two, into the eye's picture
void Restore(IDirect3DDevice9* d, const Saved& old);
void OnPresent();  // frame boundary, after tabletop knows the finished frame

}  // namespace lhobvr::target_ring
