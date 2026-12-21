// Stage 4 comfort vignette (comfort.vignette, comfort.vignette_strength): when
// the table slides faster than Harry runs (catch-ups, long glides), the edges
// of the view close in as a dark oval, so the moving world fills less of your
// side vision. Drawn on the back buffer at Present, before the eye copy, with
// D3D9 Clear rectangles only - the game uses a PURE device, whose state we
// can't read back, and Clear changes no state.
#include "render/vignette.h"

#include <windows.h>
#include <d3d9.h>

#include <cmath>
#include <vector>

#include "core/config.h"
#include "core/time_scale.h"
#include "diagnostics/log.h"
#include "render/tabletop.h"

namespace lhobvr::vignette {
namespace {
constexpr float kStart = 0.15f;  // room m/s: faster than Harry runs (~0.13)
constexpr float kFull = 0.5f;
constexpr int kBands = 48;
float g_amount = 0.0f;
LONGLONG g_last = 0;
}  // namespace

float Radius(float strength, float amount) { return 1.42f - 0.75f * strength * amount; }

void BuildRects(int w, int h, float r, std::vector<D3DRECT>& out) {
    out.clear();
    const float cx = w * 0.5f, hw = w * 0.5f;
    for (int b = 0; b < kBands; ++b) {
        const LONG y0 = h * b / kBands, y1 = h * (b + 1) / kBands;
        const float ny = ((y0 + y1) * 0.5f - h * 0.5f) / (h * 0.5f);
        if (std::fabs(ny) >= r) {
            out.push_back({0, y0, w, y1});
            continue;
        }
        const float half = std::sqrt(r * r - ny * ny) * hw;
        const LONG left = static_cast<LONG>(cx - half), right = static_cast<LONG>(cx + half);
        if (left > 0) out.push_back({0, y0, left, y1});
        if (right < w) out.push_back({right, y0, w, y1});
    }
}

void OnPresent(IDirect3DDevice9* dev) {
    const auto cfg = live_config::Get();
    const LONGLONG now = time_scale::RealQpc();
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    float dt = g_last ? static_cast<float>(now - g_last) / static_cast<float>(f.QuadPart) : 0.0f;
    g_last = now;
    if (dt < 0.0f || dt > 0.25f) dt = 0.25f;
    const float v = tabletop::SlideSpeed();
    float want = (v - kStart) / (kFull - kStart);
    want = want < 0.0f ? 0.0f : (want > 1.0f ? 1.0f : want);
    if (!cfg->GetBool("comfort.vignette")) want = 0.0f;
    const float tau = want > g_amount ? 0.08f : 0.35f;  // close quickly, open gently
    g_amount += (want - g_amount) * (1.0f - std::exp(-dt / tau));
    const float strength = static_cast<float>(cfg->GetFloat("comfort.vignette_strength"));
    const float r = Radius(strength, g_amount);
    if (r >= 1.41f) return;

    IDirect3DSurface9* bb = nullptr;
    IDirect3DSurface9* rt = nullptr;
    if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && SUCCEEDED(dev->GetRenderTarget(0, &rt)) &&
        bb == rt) {  // only when the back buffer is bound (it is at Present); never rebind on a pure device
        D3DSURFACE_DESC d{};
        bb->GetDesc(&d);
        static std::vector<D3DRECT> rects;
        BuildRects(static_cast<int>(d.Width), static_cast<int>(d.Height), r, rects);
        if (!rects.empty()) dev->Clear(static_cast<DWORD>(rects.size()), rects.data(), D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_I("vignette: first shown (table sliding %.2f m/s)", v);
        }
    }
    if (rt) rt->Release();
    if (bb) bb->Release();
}

}  // namespace lhobvr::vignette
