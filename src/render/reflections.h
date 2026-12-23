// render.steady_reflections (BUG-027): puddles, water and shiny things mirror a
// fixed picture of the surroundings as if it were endlessly far away. On a
// desk-size world that picture slides along with the head. Mirroring surfaces are
// given the game camera's place instead of the eye's to work out what they mirror
// (see core/shader_scan.h).
#pragma once
#include <d3d9.h>

#include <vector>

namespace lhobvr::reflections {

// A new pixel shader is about to be made: the code to use (buf holds a changed one).
const DWORD* Rewrite(const DWORD* code, std::vector<uint32_t>& buf);
void NotePixelShader(const DWORD* code, IDirect3DPixelShader9* ps, bool changed);  // code: the game's own
void NoteVertexShader(const DWORD* code, IDirect3DVertexShader9* vs);  // developer tool only
void SetVertexShader(IDirect3DVertexShader9* vs);
void SetPixelShader(IDirect3DPixelShader9* ps);  // the one in use from now on
void OnPresent();                                // once per frame: setting, camera places
bool Hidden();                                   // dev.hide_shader: leave this draw out
void BeforeDraw(IDirect3DDevice9* dev);

}  // namespace lhobvr::reflections
