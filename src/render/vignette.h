#pragma once
// Stage 4 comfort vignette: see vignette.cpp.
#include <vector>

struct IDirect3DDevice9;
struct _D3DRECT;

namespace lhobvr::vignette {

void OnPresent(IDirect3DDevice9* dev);  // before the eye copy

// Pure helpers (unit-tested): oval radius (1.42 = fully open, in half-width /
// half-height units) and the Clear rectangles outside that oval.
float Radius(float strength, float amount);
void BuildRects(int w, int h, float r, std::vector<_D3DRECT>& out);

}  // namespace lhobvr::vignette
