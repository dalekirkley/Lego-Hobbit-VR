// vr.second_eye = from_depth (standalone Steam Frame, docs/STANDALONE_FRAME.md):
// the game draws one picture per 3D pair; the other eye's picture is made from it
// and from the game's own depth picture (g_SceneDepthTex, which its lighting reads).
#pragma once
#include <d3d9.h>

namespace lhobvr::second_eye {
void NotePixelShader(const DWORD* code, IDirect3DPixelShader9* ps);  // every pixel shader the game makes
void OnSetPixelShader(IDirect3DPixelShader9* ps);
void BeforeDraw(IDirect3DDevice9* d);  // every draw of the game: cheap unless it reads the depth picture
void BeforeFinalFilter(IDirect3DDevice9* d);  // the scene is drawn; soon the minimap stamps its outline into the depth picture
bool WantsDepth(IDirect3DDevice9* d, DWORD clearFlags);  // the game is about to wipe the depth picture this frame's other eye needs
void TakeDepth(IDirect3DDevice9* d);   // ...read it now
void OnPresent(bool pairInOne);        // the frame is over, its picture handed on
void OnPreReset();

bool Usable();  // on, and the game's depth picture was there lately
// The other eye seen from the drawn one: metres of the game's world to the side
// (right = plus), and the drawn picture's 1 / tan(half width).
void SetOtherEye(float side, float scaleX);
// Fill `to` (the other eye's picture) from `from`. False: nothing drawn.
bool Make(IDirect3DDevice9* d, IDirect3DTexture9* from, IDirect3DTexture9* to);
void Shot(IDirect3DDevice9* d, IDirect3DTexture9* left, IDirect3DTexture9* right);  // developer look: lhobvr_eyeshot
}  // namespace lhobvr::second_eye
