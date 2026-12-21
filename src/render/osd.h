#pragma once
#include <d3d9.h>
namespace lhobvr::osd {
// Draws the adjust readout (view window / edge values) on the back buffer at
// Present, while those values are being adjusted in VR.
void OnPresent(IDirect3DDevice9* dev);
}  // namespace lhobvr::osd
