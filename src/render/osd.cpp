// On-screen readout in the headset (play.outside_view_window adjusting, PLAYTEST-4l:
// "show the values on screen as I adjust"). The game uses a PURE D3D9 device, so
// nothing can be drawn with its own state; the letters are built from Clear
// rectangles (a 5x7 pixel font), like the vignette. Drawn on the back buffer at
// Present, before the eye copy, centred where the game camera looks.
#include "render/osd.h"

#include <windows.h>
#include <d3d9.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "render/tabletop.h"

namespace lhobvr::osd {
namespace {

struct Glyph {
    char c;
    unsigned char rows[7];  // 5 bits per row, bit 4 = leftmost
};
const Glyph kFont[] = {
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}}, {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}}, {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}}, {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}}, {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}}, {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}}, {' ', {0, 0, 0, 0, 0, 0, 0}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}}, {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'N', {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11}}, {'D', {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}}, {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}}, {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
};

const Glyph* Find(char c) {
    for (const auto& g : kFont)
        if (g.c == c) return &g;
    return nullptr;
}

// Rectangles for `text` with its top-left at (x, y), `px` pixels per font pixel.
void TextRects(const char* text, LONG x, LONG y, LONG px, std::vector<D3DRECT>& out) {
    for (const char* p = text; *p; ++p, x += 6 * px) {
        const Glyph* g = Find(*p);
        if (!g) continue;
        for (int r = 0; r < 7; ++r) {
            int c = 0;
            while (c < 5) {
                if (!(g->rows[r] & (0x10 >> c))) { ++c; continue; }
                int e = c;
                while (e < 5 && (g->rows[r] & (0x10 >> e))) ++e;  // one rectangle per run
                out.push_back({x + c * px, y + r * px, x + e * px, y + (r + 1) * px});
                c = e;
            }
        }
    }
}

}  // namespace

void OnPresent(IDirect3DDevice9* dev) {
    float window = 0, soft = 0, u = 0, v = 0, ss = 1;
    if (!tabletop::FadeReadout(window, soft, u, v, ss)) return;
    IDirect3DSurface9* bb = nullptr;
    IDirect3DSurface9* rt = nullptr;
    if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && SUCCEEDED(dev->GetRenderTarget(0, &rt)) &&
        bb == rt) {  // only when the back buffer is bound (it is at Present); never rebind on a pure device
        D3DSURFACE_DESC d{};
        bb->GetDesc(&d);
        char l1[32], l2[32], l3[32];
        snprintf(l1, sizeof(l1), "WINDOW %.2f", window);
        snprintf(l2, sizeof(l2), "EDGE %.2f", soft);
        snprintf(l3, sizeof(l3), "SS %.2f", ss);
        const LONG px = d.Height / 180 > 2 ? d.Height / 180 : 2;
        const LONG w = 11 * 6 * px, h = 3 * 9 * px;
        LONG x = static_cast<LONG>(u * d.Width) - w / 2;
        LONG y = static_cast<LONG>(v * d.Height) - h - 6 * px;  // just above where the game camera looks
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x + w + 2 * px > static_cast<LONG>(d.Width)) x = d.Width - w - 2 * px;
        if (y + h + 2 * px > static_cast<LONG>(d.Height)) y = d.Height - h - 2 * px;
        const D3DRECT box{x - 2 * px, y - 2 * px, x + w + 2 * px, y + h + 2 * px};
        dev->Clear(1, &box, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
        static std::vector<D3DRECT> rects;
        rects.clear();
        TextRects(l1, x, y, px, rects);
        TextRects(l2, x, y + 9 * px, px, rects);
        TextRects(l3, x, y + 18 * px, px, rects);
        if (!rects.empty()) dev->Clear(static_cast<DWORD>(rects.size()), rects.data(), D3DCLEAR_TARGET, D3DCOLOR_XRGB(255, 230, 120), 1.0f, 0);
    }
    if (rt) rt->Release();
    if (bb) bb->Release();
}

}  // namespace lhobvr::osd
