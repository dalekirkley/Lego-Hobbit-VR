// hud.hide_player_marker: leaves out the pulsing blue ring the game paints on the
// ground under the character being played. It comes from the pass that paints the
// soft shadows under characters, but with a pixel shader of its own (the only one
// with both "blobShadow_tex" and "g_BlobShadows_FS"), so the shadows stay.
#pragma once
#include <d3d9.h>

namespace lhobvr::player_marker {

void NotePixelShader(const DWORD* code, IDirect3DPixelShader9* ps);
void SetPixelShader(IDirect3DPixelShader9* ps);  // the one in use from now on
bool Hidden(IDirect3DDevice9* dev);              // leave this draw out
void OnPresent();                                // once per frame: the setting

}  // namespace lhobvr::player_marker
