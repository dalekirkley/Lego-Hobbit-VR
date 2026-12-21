#pragma once
// hud.panel (Stage 8): the game's 2D HUD on a panel in the room - see hud_panel.cpp.
#include <d3d9.h>
struct IDirect3DVertexShader9;
namespace lhobvr::hud_panel {
void Install(IDirect3DDevice9* dev, bool deviceIsEx, bool reconInstalled);  // after CreateDevice
// A new vertex shader (from our own CreateVertexShader hook, or the stutter
// probe's when it owns that hook).
void NoteVertexShader(const unsigned long* code, IDirect3DVertexShader9* vs);
bool OwnsIndexedDraw();  // its DrawIndexedPrimitive hook is in (target_ring rides on it)
// The Hobbit: its SetViewport hook calls this for every viewport the game sets
// (the HUD panel scales it to its own picture while it draws the HUD there).
HRESULT FilterViewport(IDirect3DDevice9* d, const D3DVIEWPORT9* vp,
                       HRESULT(STDMETHODCALLTYPE* real)(IDirect3DDevice9*, const D3DVIEWPORT9*));
void OnPresentStart();  // first thing in Present: the HUD phase is over
void OnPresent();       // after xr_bridge::OnPresent, before tabletop::OnPresent (FrameEye = the finished frame)
}  // namespace lhobvr::hud_panel
