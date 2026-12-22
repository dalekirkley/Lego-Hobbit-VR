#include "render/motion_bars.h"

#include <windows.h>
#include <d3d9.h>

#include <cmath>
#include <cstdint>

#include "core/config.h"
#include "core/time_scale.h"
#include "diagnostics/log.h"
#include "vr/xr_bridge.h"

namespace lhobvr::motion_bars {
namespace {

// 0.40 picture widths a second: about how fast the scenery moves while walking
constexpr double kWidthsPerSec = 0.40;

// The headset's rate, snapped to a real one so the step stays exactly the same
// every picture; the bars keep their speed at any rate.
double PicturesPerSec() {
    static double s_rate = 72.0;
    const xr_bridge::EyeTarget t = xr_bridge::NextEye();
    if (!t.valid || t.stereo || !t.minNextNs) return s_rate;
    const double hz = 1e9 / static_cast<double>(t.minNextNs);
    for (const double r : {72.0, 80.0, 90.0, 120.0, 144.0})
        if (std::fabs(hz - r) < r * 0.03 && r != s_rate) {
            LOG_I("motion_bars: headset rate %.0f a second", r);
            s_rate = r;
        }
    return s_rate;
}

constexpr int kBars = 8;

void Row(IDirect3DDevice9* dev, IDirect3DSurface9* back, const D3DSURFACE_DESC& d, LONG top, LONG height, double widths,
         D3DCOLOR bar) {
    const LONG w = static_cast<LONG>(d.Width);
    const RECT strip{0, top, w, top + height};
    dev->ColorFill(back, &strip, D3DCOLOR_XRGB(24, 24, 24));
    const double pitch = static_cast<double>(w) / kBars;
    const LONG thick = w / 90;
    const double off = std::fmod(widths * w, pitch);
    for (int i = 0; i < kBars; ++i) {
        const LONG x = static_cast<LONG>(std::floor(off + i * pitch + 0.5));
        const RECT r{x, top, x + thick < w ? x + thick : w, top + height};
        if (r.right > r.left) dev->ColorFill(back, &r, bar);
    }
}

}  // namespace

void OnPresent(IDirect3DDevice9* dev) {
    const auto cfg = live_config::Get();
    static bool s_on = false;
    const bool on = cfg->GetBool("table.gameplay_screen") && cfg->GetBool("table.motion_bars");
    if (on != s_on) {
        s_on = on;
        LOG_I("motion_bars: %s", on ? "on (top: same step every picture, bottom: game clock)" : "off");
    }
    if (!on) return;
    static double s_top = 0.0;  // widths moved
    s_top = std::fmod(s_top + kWidthsPerSec / PicturesPerSec(), 1.0);
    int64_t f = 0;
    const int64_t g = time_scale::GameFrameStart(&f);
    IDirect3DSurface9* back = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back))) return;
    D3DSURFACE_DESC d{};
    back->GetDesc(&d);
    const LONG h = static_cast<LONG>(d.Height), rowH = h / 12;
    Row(dev, back, d, h / 5, rowH, s_top, D3DCOLOR_XRGB(255, 255, 255));
    if (f > 0) Row(dev, back, d, h * 7 / 10, rowH, static_cast<double>(g) / static_cast<double>(f) * kWidthsPerSec, D3DCOLOR_XRGB(255, 200, 40));
    back->Release();
}

}  // namespace lhobvr::motion_bars
