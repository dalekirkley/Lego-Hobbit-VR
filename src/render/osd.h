#pragma once
#include <d3d9.h>
namespace lhobvr::osd {
// Draws the adjust readout (view window / edge values) on the back buffer at
// Present, while those values are being adjusted in VR.
void OnPresent(IDirect3DDevice9* dev);
// VR Options rows (ui/vr_options.cpp): `count` lines, `chosen` highlighted.
void DrawMenu(IDirect3DDevice9* dev, const char* const* lines, int count, int chosen);
}  // namespace lhobvr::osd
