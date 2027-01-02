// hud.panel (Stage 8, D-035): the game paints its 2D HUD (hearts, studs,
// counters, "Press F2 to start", the hub's progress panel) straight onto each
// eye's picture with one sprite vertex shader (vs_3_0, constants kTint and
// uvOffset01, no camera; frame dumps 2026-12-13). In the headset that sits at
// the same spot in both eyes - infinitely far, stuck to your head, cut off at
// the lens edges.
// With the flag, while the headset view is on (stereo):
//   - left-eye frames: those draws go into a transparent 1920x1080 picture of
//     our own instead (premultiplied alpha: separate alpha blend ONE /
//     INVSRCALPHA, all four channels written);
//   - right-eye frames: the draws are skipped;
//   - after each published eye pair (the GPU has finished it) the picture is
//     handed to the headset host via shared memory "Local\LegoHobbitVR_HUD"
//     (two D3D9Ex shared textures, alternating). The host shows it on a panel
//     that follows your gaze (host patch 0009).
// Flat screen (menus, cutscenes, loading) is untouched: there the HUD stays
// in the flat picture. Live: switching the flag off brings the old HUD back.
// Needs the D3D9Ex device (vr.d3d9ex). Not with diagnostics.recon (same hooks).
#include "render/hud_panel.h"
#include "render/camera_hook.h"
#include "render/cinema_bars.h"
#include "render/ex_pools.h"
#include "render/world_icons.h"
#include "render/player_marker.h"
#include "render/reflections.h"
#include "render/target_ring.h"

#include <windows.h>
#include <d3d9.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "MinHook.h"
#include "core/config.h"
#include "diagnostics/log.h"
#include "diagnostics/watch.h"
#include "render/second_eye.h"
#include "render/tabletop.h"


namespace lhobvr::hud_panel {
namespace {

// Shared with the host (patch 0009 has the same layout).
struct HudShare {
    uint32_t magic;    // 'LHUD'
    uint32_t version;  // 1
    uint64_t handle[2];
    uint32_t width, height;
    volatile LONG published;      // buffer with the newest finished HUD, -1 none
    volatile LONG visible;        // 1 = show the panel
    volatile LONG64 generation;   // +1 per published HUD picture
    float distance, panelWidth, drop;  // metres: how far, how wide, how far below eye height
    uint32_t screen;     // play.cinema (host patch 0029): 1 = this HUD lies on the cinema screen, 2 = playing on that screen
    uint32_t reserved[7];
};
constexpr uint32_t kMagic = 0x4455484C;
constexpr UINT kW = 1920, kH = 1080;

using CreateVS_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const DWORD*, IDirect3DVertexShader9**);
using SetVS_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, IDirect3DVertexShader9*);
using SetRT_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
using SetRS_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DRENDERSTATETYPE, DWORD);
using SetVP_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const D3DVIEWPORT9*);
using DP_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT);
using DIP_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
using DPUP_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT);
using DIPUP_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*,
                                            D3DFORMAT, const void*, UINT);
CreateVS_t g_createVS = nullptr;
SetVS_t g_setVS = nullptr;
SetRT_t g_setRT = nullptr;
SetRS_t g_setRS = nullptr;
SetVP_t g_setVP = nullptr;
DP_t g_dp = nullptr;
DIP_t g_dip = nullptr;
DPUP_t g_dpup = nullptr;
DIPUP_t g_dipup = nullptr;

bool g_on = false;
bool g_dipHooked = false;  // DrawIndexedPrimitive is ours (target_ring then rides on it)
bool g_flag = true;  // hud.panel, read once per frame
bool g_show = true;  // hud.panel_show (BUG-019 test: capture the HUD but do not show the panel)
IDirect3DDevice9* g_dev = nullptr;
HudShare* g_share = nullptr;
IDirect3DTexture9* g_tex[2] = {};
IDirect3DSurface9* g_surf[2] = {};
IDirect3DSurface9* g_scratch = nullptr;  // right-eye HUD goes here (never shown): both eyes do the same work (BUG-019)
bool g_rightScratch = true;              // hud.panel_right_eye_draw
int g_write = 0;

// the game's HUD sprite shaders (up to 8 objects)
IDirect3DVertexShader9* g_hudVS[8] = {};
int g_hudVSCount = 0;
IDirect3DVertexShader9* g_curVS = nullptr;

// what the game has set (restored after our redirect)
IDirect3DSurface9* g_gameRT0 = nullptr;  // not AddRef'd: compared/re-set only during the frame
D3DVIEWPORT9 g_gameVP{};
bool g_haveVP = false;
DWORD g_gameRS[4] = {0xF, FALSE, D3DBLEND_ONE, D3DBLEND_ZERO};
const D3DRENDERSTATETYPE kForced[4] = {D3DRS_COLORWRITEENABLE, D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_SRCBLENDALPHA,
                                       D3DRS_DESTBLENDALPHA};
const DWORD kForcedValue[4] = {0xF, TRUE, D3DBLEND_ONE, D3DBLEND_INVSRCALPHA};

bool g_redirected = false;   // our picture is bound right now
bool g_captured = false;     // this left-eye frame drew HUD into our picture
bool g_pending = false;      // a captured picture waits for its pair to be published
int g_pendingBuf = 0;
bool g_skipping = false;     // right-eye frame: HUD draws skipped
long g_draws = 0, g_skipped = 0;
std::map<IDirect3DVertexShader9*, std::string> g_vsNames;  // every vertex shader's constant names (The Hobbit survey)
std::map<IDirect3DVertexShader9*, int> g_vsIds;
IDirect3DVertexShader9* g_tail[48] = {};  // shaders of the last draws this frame (any picture)
IDirect3DSurface9* g_tailRT[48] = {};     // ...and the picture each went into
unsigned g_tailN = 0;
DWORD g_gameSrcBlend = D3DBLEND_ONE;
DWORD g_gameDestBlend = D3DBLEND_ZERO;  // the game's colour blend (D3DRS_DESTBLEND)
bool g_additiveAlpha = false;           // our alpha blend is "leave alpha alone" right now
bool g_survey = false;                    // recording the survey this frame (one frame every 10 s)
// The Hobbit (D-016): its HUD is everything drawn into the finished picture
// after the final filter pass (shader g_MainFilterVS), before the one copy
// onto the screen - 2D sprites and 3D icons alike.
// hud.ring_world_panel (BUG-037): the list had 16 places, all taken while loading, and the
// shadow world (Bilbo wearing the ring) uses a later one: its HUD stayed in the eyes' pictures.
constexpr int kFilters = 128, kOldFilters = 16;
bool g_allFilters = true;
IDirect3DVertexShader9* g_filterVS[kFilters] = {};
int g_filterCount = 0;
bool g_afterFilter = false;              // the final filter has run this frame
IDirect3DSurface9* g_hudRT = nullptr;    // ...into this picture (the HUD goes on top of it)
IDirect3DSurface9* g_redirFrom = nullptr;  // the game's picture our redirect stands in for
IDirect3DSurface9* g_back = nullptr;  // back buffer, refreshed each Present (not AddRef'd)

bool IsHudShader(const DWORD* code) {
    // Bytecode ends with 0x0000FFFF; scan for the constant table's names.
    size_t n = 0;
    while (n < 4096 && code[n] != 0x0000FFFF) ++n;
    const char* b = reinterpret_cast<const char*>(code);
    const size_t len = n * 4;
    auto has = [&](const char* s) {
        const size_t m = std::strlen(s);
        for (size_t i = 0; i + m <= len; ++i)
            if (std::memcmp(b + i, s, m) == 0) return true;
        return false;
    };
    return has("kTint") && has("uvOffset01") && !has("viewProj") && !has("world");
}

bool ForcedIndex(D3DRENDERSTATETYPE s, int& i) {
    for (i = 0; i < 4; ++i)
        if (kForced[i] == s) return true;
    return false;
}

// Direct3D 9 draws nothing when the depth picture is smaller than the one drawn into:
// with a game picture under 1920x1080 the panel stayed empty. It is taken off meanwhile.
IDirect3DSurface9* g_depthAside = nullptr;

// Before every HUD draw: the game sets its depth picture again halfway through the HUD.
void SmallDepthAside() {
    IDirect3DSurface9* ds = nullptr;
    if (FAILED(g_dev->GetDepthStencilSurface(&ds)) || !ds) return;
    D3DSURFACE_DESC dd{};
    ds->GetDesc(&dd);
    if (dd.Width >= kW && dd.Height >= kH) {
        ds->Release();
        return;
    }
    const bool again = g_depthAside != nullptr;
    g_dev->SetDepthStencilSurface(nullptr);
    if (again) g_depthAside->Release();
    g_depthAside = ds;
    static bool said[2] = {};
    if (!said[again]) said[again] = true, LOG_I("hud_panel: depth picture %ux%u is smaller than the panel - taken off while the HUD is drawn%s", dd.Width, dd.Height, again ? " (set again by the game)" : "");
}

void EndRedirect() {
    if (!g_redirected) return;
    g_redirected = false;
    if (g_gameRT0) g_setRT(g_dev, 0, g_gameRT0);
    if (g_depthAside) g_dev->SetDepthStencilSurface(g_depthAside), g_depthAside->Release(), g_depthAside = nullptr;
    if (g_haveVP) g_setVP(g_dev, &g_gameVP);
    for (int i = 0; i < 4; ++i) g_setRS(g_dev, kForced[i], g_gameRS[i]);
}

// vr.render_resolution = 4x3: a narrower picture keeps its shape, in the middle of
// the panel. How much of the panel's width it takes (16:9: all of it).
UINT PanelWidthUsed() {
    D3DSURFACE_DESC bd{};
    if (!g_back || FAILED(g_back->GetDesc(&bd)) || !bd.Height) return kW;
    if (static_cast<UINT64>(bd.Width) * kH * 100 >= static_cast<UINT64>(bd.Height) * kW * 99) return kW;
    return bd.Width * kH / bd.Height;
}

void BeginRedirect(bool scratch) {
    g_redirected = true;
    g_redirFrom = g_gameRT0;
    SmallDepthAside();
    g_setRT(g_dev, 0, scratch ? g_scratch : g_surf[g_write]);  // also sets the viewport to the whole picture
    if (scratch) {
        g_dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0x00000000, 1.0F, 0);
    } else {
        if (!g_captured) g_dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0x00000000, 1.0F, 0);
        g_captured = true;
    }
    if (const UINT w = PanelWidthUsed(); w != kW) {  // the minimap is drawn without setting one itself
        const D3DVIEWPORT9 v{(kW - w) / 2, 0, w, kH, 0.0f, 1.0f};
        g_setVP(g_dev, &v);
    }
    for (int i = 0; i < 4; ++i) g_setRS(g_dev, kForced[i], kForcedValue[i]);
    g_additiveAlpha = false;
}

// The Hobbit (D-016): glows the game adds on top (DESTBLEND = ONE) must not make
// the panel solid - they add light but leave the see-through value as it is
// (premultiplied alpha: colour with alpha 0 just adds light).
void MatchAlphaToBlend() {
    const bool add = g_gameDestBlend == D3DBLEND_ONE;
    if (add == g_additiveAlpha) return;
    g_additiveAlpha = add;
    g_setRS(g_dev, D3DRS_SRCBLENDALPHA, add ? D3DBLEND_ZERO : D3DBLEND_ONE);
    g_setRS(g_dev, D3DRS_DESTBLENDALPHA, add ? D3DBLEND_ONE : D3DBLEND_INVSRCALPHA);
}

// true: the draw is the HUD and was handled (drawn into our picture or skipped)
enum class Hud { NotHud, Draw, Scratch, Skip };
Hud Classify() {
    if (g_on && g_curVS && g_survey) {
        if (g_tailN == 48) {
            std::memmove(g_tail, g_tail + 1, sizeof(g_tail) - sizeof(g_tail[0]));
            std::memmove(g_tailRT, g_tailRT + 1, sizeof(g_tailRT) - sizeof(g_tailRT[0]));
            --g_tailN;
        }
        g_tail[g_tailN] = g_curVS, g_tailRT[g_tailN] = g_gameRT0, ++g_tailN;
    }
    if (!g_on || !g_curVS || !g_back) return Hud::NotHud;
    for (int i = 0, n = g_allFilters ? g_filterCount : std::min(g_filterCount, kOldFilters); i < n; ++i)
        if (g_filterVS[i] == g_curVS) {
            g_afterFilter = true, g_hudRT = g_gameRT0;  // the last filter pass names the finished picture
            return Hud::NotHud;
        }
    bool hud = g_afterFilter && g_hudRT && g_gameRT0 == g_hudRT && g_hudRT != g_back;  // The Hobbit
    if (!hud && g_gameRT0 == g_back)
        for (int i = 0; i < g_hudVSCount && !hud; ++i) hud = g_hudVS[i] == g_curVS;  // Harry Potter's rule
    if (!hud) return Hud::NotHud;
    if (!g_flag) return Hud::NotHud;
    const int eye = tabletop::FramePairInOne() || tabletop::FrameHudAside() ? 0 : tabletop::FrameEye();
    if (eye < 0 && !g_show && tabletop::CinemaPlay()) return Hud::Skip;  // VR Options > HUD Off
    if (eye < 0) return Hud::NotHud;  // flat screen: the HUD stays in the picture
    if (eye == 0) return Hud::Draw;
    return g_rightScratch && g_scratch ? Hud::Scratch : Hud::Skip;
}

// developer check (with lhobvr_hudshot and diagnostics.recon): what each HUD draw of one picture is given
// hud.flare_in_world (BUG-030): a bright light's lens flare (the glow of a drawn
// bow) is drawn with the HUD: 12 discs of 100 triangles and one square, added on
// top (ONE/ONE), placed straight in screen space (identity viewProj). It belongs
// on the light in each eye's picture, not on the panel.
bool g_flareOn = true;
bool g_wasFlare = false;  // the HUD draw before this one was part of a flare
bool ScreenSpace() {  // placed straight on the screen: viewProj is the identity
    float m[16];
    if (FAILED(g_dev->GetVertexShaderConstantF(0, m, 4))) return false;
    for (int i = 0; i < 16; ++i)
        if (m[i] != (i % 5 == 0 ? 1.0f : 0.0f)) return false;
    return true;
}
bool IsFlare(UINT prims) {
    return g_flareOn && (prims == 100 || (prims == 2 && g_wasFlare)) && g_gameSrcBlend == D3DBLEND_ONE &&
           g_gameDestBlend == D3DBLEND_ONE && ScreenSpace();
}

// hud.minimap_shape (BUG-031): the game shapes its round minimap (one strip of 27
// triangles) with the main camera's height/width, which is the headset's here, so
// it came out 16/9 too wide. Drawn through a narrower viewport, its left edge kept.
bool g_mapOn = true;
constexpr UINT kMapTriangles = 27;
int g_dpType = 0;
UINT g_dpStart = 0;  // first corner of the DrawPrimitive call under way
// Known by its corners: straight on the screen, in the lower left. (Its shader does
// not use viewProj, so what is in there is left over from the draw before.)
bool InMapCorner() {
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(g_dev->GetStreamSource(0, &vb, &off, &stride)) || !vb) return false;
    bool in = false;
    void* p = nullptr;
    if (stride >= 8 && SUCCEEDED(vb->Lock(off + g_dpStart * stride, stride * 4, &p, D3DLOCK_READONLY | D3DLOCK_NOOVERWRITE))) {
        in = true;
        for (int v = 0; v < 4; ++v) {
            float c[2];
            std::memcpy(c, static_cast<const char*>(p) + v * stride, sizeof(c));
            in &= c[0] > -1.1f && c[0] < 0.0f && c[1] > -1.1f && c[1] < 0.0f;
        }
        vb->Unlock();
    }
    vb->Release();
    return in;
}
// play.cinema_wide: the camera is wider than the HUD's layout, so the map came out too
// narrow. A wider viewport would not fit in the panel: its corners are moved instead.
bool DrawMapWider(const char* kind, UINT prims, HRESULT& hr) {
    if (!g_mapOn || prims != kMapTriangles || (g_dpType != D3DPT_TRIANGLESTRIP && g_dpType != D3DPT_TRIANGLELIST) || kind[1] != 'P' || kind[2] != 0 || !InMapCorner()) return false;
    float fov, game, used;
    if (!camera_hook::GameLens(fov, game) || !camera_hook::UsedLens(fov, used) || used <= 0.0f) return false;
    const float s = game / used;
    if (!(s > 1.01f && s < 2.0f)) return false;
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(g_dev->GetStreamSource(0, &vb, &off, &stride)) || !vb) return false;
    static char s_v[kMapTriangles * 3 * 64];
    const UINT n = g_dpType == D3DPT_TRIANGLELIST ? kMapTriangles * 3 : kMapTriangles + 2;
    void* p = nullptr;
    bool ok = false;
    if (stride >= 8 && stride <= 64 && SUCCEEDED(vb->Lock(off + g_dpStart * stride, stride * n, &p, D3DLOCK_READONLY | D3DLOCK_NOOVERWRITE))) {
        std::memcpy(s_v, p, stride * n);
        vb->Unlock();
        ok = true;
        float left = 1.0f, x = 0.0f;
        for (UINT v = 0; v < n; ++v) std::memcpy(&x, s_v + v * stride, 4), left = std::fmin(left, x);
        for (UINT v = 0; v < n; ++v) std::memcpy(&x, s_v + v * stride, 4), x = left + (x - left) * s, std::memcpy(s_v + v * stride, &x, 4);
        hr = g_dpup(g_dev, static_cast<D3DPRIMITIVETYPE>(g_dpType), prims, s_v, stride);
        g_dev->SetStreamSource(0, vb, off, stride);  // the call above takes it off
    }
    vb->Release();
    return ok;
}
constexpr float kMapLeft = 0.0214f;  // its left edge, part of the panel's width
bool MapViewport(const char* kind, UINT prims, D3DVIEWPORT9& vp, D3DVIEWPORT9& old) {
    if (!g_mapOn || prims != kMapTriangles || kind[1] != 'P' || kind[2] != 0 || !InMapCorner()) return false;
    float fov, game, used;
    if (!camera_hook::GameLens(fov, game) || !camera_hook::UsedLens(fov, used) || used <= 0.0f) return false;
    const float s = game / used;
    if (!(s > 0.2f && s < 0.99f) || FAILED(g_dev->GetViewport(&old))) return false;
    vp = old;
    vp.Width = static_cast<DWORD>(old.Width * s + 0.5f);
    vp.X = old.X + static_cast<DWORD>(old.Width * kMapLeft * (1.0f - s) + 0.5f);
    return true;
}

// hud.world_icons_shape (BUG-037): the game builds the "hold B" meter and the portrait of
// a hidden character in front of its own camera, but they were drawn with the headset
// eye's: squashed, and out of place (the meter beside its letter).
bool g_worldIcons = true;
bool WorldIconMatrix(const char* kind, UINT prims, float out[16]) {
    if (!g_worldIcons || prims > 100) return false;
    float c[16], w[16], cam[16];
    if (FAILED(g_dev->GetVertexShaderConstantF(0, c, 4)) || FAILED(g_dev->GetVertexShaderConstantF(48, w, 4))) return false;
    world_icons::Lens game{}, used{};
    if (!camera_hook::IconCameraWorld(cam) || !camera_hook::GameLens(game.fov, game.hw) || !camera_hook::UsedLens(used.fov, used.hw)) return false;
    if (std::fabs(std::hypot(c[1], c[5], c[9]) * used.TanY() - 1) > 0.02f || ScreenSpace()) return false;  // not drawn with the headset's lens
    bool plain = true;  // built straight in the world
    for (int i = 0; i < 16; ++i) plain &= w[i] == (i % 5 == 0 ? 1.0f : 0.0f);
    if (!plain) {
        if (prims != 2 || !world_icons::IsIcon(w, cam)) return false;
        world_icons::GameView(cam, game, out);
        return true;
    }
    if (prims < 10 || g_dpType != D3DPT_TRIANGLESTRIP || kind[1] != 'P' || kind[2] != 0) return false;
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(g_dev->GetStreamSource(0, &vb, &off, &stride)) || !vb) return false;
    static float s_p[128][3];
    const int n = static_cast<int>(prims) + 2;
    bool ok = false;
    void* p = nullptr;
    if (stride >= 12 && SUCCEEDED(vb->Lock(off + g_dpStart * stride, stride * n, &p, D3DLOCK_READONLY | D3DLOCK_NOOVERWRITE))) {
        for (int v = 0; v < n; ++v) std::memcpy(s_p[v], static_cast<const char*>(p) + v * stride, 12);
        vb->Unlock();
        ok = world_icons::MeterMatrix(s_p, n, cam, game, used, out);
    }
    vb->Release();
    return ok;
}

int g_dumpDraws = 0;  // 1 = the next left-eye picture
int g_onlyDraw = 0;   // dev.hud_only_draw: show just this HUD draw of each picture (0 = all)
int g_drawIdx = 0;    // HUD draws so far in this picture
void DumpDraw(const char* kind, UINT prims) {
    static float c[256][4];
    g_dev->GetVertexShaderConstantF(0, &c[0][0], 256);
    std::string t;
    char b[200];
    for (int i = 11; i < 253; ++i) {  // anything shaped like a world matrix
        const bool rows = c[i][3] == 0 && c[i + 1][3] == 0 && c[i + 2][3] == 0 && c[i + 3][3] == 1;
        const bool cols = c[i + 3][0] == 0 && c[i + 3][1] == 0 && c[i + 3][2] == 0 && c[i + 3][3] == 1;
        const float* m = c[i];
        const float n = fabsf(m[0]) + fabsf(m[1]) + fabsf(m[2]);
        if (!(rows || cols) || n < 1e-5f) continue;
        snprintf(b, sizeof(b), "%s%d[%.4g %.4g %.4g | %.4g %.4g %.4g | %.4g %.4g %.4g | %.5g %.5g %.5g] ", rows ? "r" : "c", i, m[0], m[1], m[2],
                 m[4], m[5], m[6], m[8], m[9], m[10], rows ? m[12] : m[3], rows ? m[13] : m[7], rows ? m[14] : m[11]);
        if (t.size() < 700) t += b;
    }
    LOG_I("hud_draw: %s %u vs%d cam %.4g %.4g %.4g | %s", kind, prims, g_vsIds.count(g_curVS) ? g_vsIds[g_curVS] : 0, c[8][0], c[8][1],
          c[8][2], t.c_str());
}

// developer check (lhobvr_draws with diagnostics.recon): every draw after the
// final filter of one picture, on the flat screen too, with its first corners
int g_flatDump = 0;
void DumpFlat(const char* kind, UINT prims) {
    float m[16], w[16], pc[4] = {};
    g_dev->GetVertexShaderConstantF(0, m, 4), g_dev->GetVertexShaderConstantF(48, w, 4), g_dev->GetPixelShaderConstantF(0, pc, 1);
    DWORD ab = 0, sb = 0, db = 0;
    g_dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &ab), g_dev->GetRenderState(D3DRS_SRCBLEND, &sb), g_dev->GetRenderState(D3DRS_DESTBLEND, &db);
    std::string t;
    char b[120];
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (SUCCEEDED(g_dev->GetStreamSource(0, &vb, &off, &stride)) && vb) {
        void* p = nullptr;
        const UINT n = g_afterFilter && strcmp(kind, "DP") == 0 ? (g_dpType == D3DPT_TRIANGLELIST ? prims * 3 : prims + 2) : 4;  // DP: all corners
        if (stride && SUCCEEDED(vb->Lock(off + g_dpStart * stride, stride * n, &p, D3DLOCK_READONLY | D3DLOCK_NOOVERWRITE))) {
            for (UINT v = 0; v < n && t.size() < 7000; ++v) {
                const float* f = reinterpret_cast<const float*>(static_cast<const char*>(p) + v * stride);
                snprintf(b, sizeof(b), "(%.3f %.3f %.3f %08lx) ", f[0], f[1], f[2], stride >= 16 ? reinterpret_cast<const DWORD*>(f)[3] : 0);
                t += b;
            }
            vb->Unlock();
        }
        vb->Release();
    }
    LOG_I("flat_draw: %s %u rt %03X%s vs%d eye %d blend %lu %lu/%lu vp [%.4g %.4g | %.4g %.4g | %.4g %.4g] world [%.4g %.4g | %.4g %.4g | %.4g %.4g %.4g] ps0 %.3g %.3g %.3g %.3g stride %u type %d",
          kind, prims, static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_gameRT0) & 0xFFF), g_afterFilter ? " after" : "", g_vsIds.count(g_curVS) ? g_vsIds[g_curVS] : 0, tabletop::FrameEye(), ab, sb, db, m[0], m[5], m[10], m[15], m[12], m[13], w[0], w[1],
          w[4], w[5], w[12], w[13], w[14], pc[0], pc[1], pc[2], pc[3], stride, g_dpType);
    for (size_t i = 0; i < t.size(); i += 850) LOG_I("flat_vtx: %s", t.substr(i, 850).c_str());
    if (!g_afterFilter || g_flatDump != 2) return;
    static float c[256][4];
    g_dev->GetVertexShaderConstantF(0, &c[0][0], 256);
    t.clear();
    for (int i = 0; i < 32; ++i) {
        if (c[i][0] == 0 && c[i][1] == 0 && c[i][2] == 0 && c[i][3] == 0) continue;
        snprintf(b, sizeof(b), "c%d(%.4g %.4g %.4g %.4g) ", i, c[i][0], c[i][1], c[i][2], c[i][3]);
        if (t.size() < 3400) t += b;
    }
    for (size_t i = 0; i < t.size(); i += 850) LOG_I("flat_const: %s", t.substr(i, 850).c_str());
    ex_pools::LogCallers("flat_from", reinterpret_cast<const void* const*>(_AddressOfReturnAddress()));
}

// cutscene.bars_detect (BUG-033): is this draw one of the game's cinema bars?
bool g_barsOn = true;
long g_bars3D = 0, g_barsFlat = 0;  // bars since the last summary, in 3D and on the flat screen
bool IsCinemaBar(const char* kind, UINT prims) {
    if (prims != 2 || kind[1] != 'P' || kind[2] != 0) return false;
    if (!g_afterFilter) return false;  // any picture: some scenes draw them into a copy, not the filter's own
    DWORD blend = 0;
    if (FAILED(g_dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend)) || blend) return false;  // the bars are solid
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(g_dev->GetStreamSource(0, &vb, &off, &stride)) || !vb) return false;
    bool bar = false;
    void* p = nullptr;
    if (stride == 20 && SUCCEEDED(vb->Lock(off + g_dpStart * stride, stride * 3, &p, D3DLOCK_READONLY | D3DLOCK_NOOVERWRITE))) {
        float c[3][2];
        for (int v = 0; v < 3; ++v) std::memcpy(c[v], static_cast<const char*>(p) + v * stride, sizeof(c[v]));
        vb->Unlock();
        bar = cinema_bars::IsBar(c);
    }
    vb->Release();
    return bar;
}

bool IsPlain(const float w[16]) {  // no placement of its own
    static const float one[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int i = 0; i < 16; ++i)
        if (fabsf(w[i] - one[i]) > 1e-4f) return false;
    return true;
}
int g_hideTriangles = 0;  // dev.hide_triangles: leave out the draws with this many triangles (0 = none)
// developer check (lhobvr_alldraws with diagnostics.recon, BUG-035): every draw of
// one picture with where it is placed, and the cameras it is drawn with
int g_allDump = 0, g_allIdx = 0;
void DumpAll(const char* kind, UINT prims) {
    static float s_vp[32];
    float vp[36], w[16];
    if (FAILED(g_dev->GetVertexShaderConstantF(0, vp, 9)) || FAILED(g_dev->GetVertexShaderConstantF(48, w, 4))) return;
    if (!g_allIdx++) {
        float eye[16], game[16];
        tabletop::LastView(eye);
        const bool ok = camera_hook::MainCameraWorld(game);
        for (const float* m : {eye, game})
            LOG_I("all_cam: %s %d eye %d [%.5f %.5f %.5f | %.5f %.5f %.5f | %.5f %.5f %.5f | %.5f %.5f %.5f]", m == eye ? "eye" : "game", ok, tabletop::FrameEye(), m[0], m[1],
                  m[2], m[4], m[5], m[6], m[8], m[9], m[10], m[12], m[13], m[14]);
        memset(s_vp, 0, sizeof(s_vp));
    }
    if (memcmp(s_vp, vp, sizeof(s_vp)) != 0) {
        memcpy(s_vp, vp, sizeof(s_vp));
        LOG_I("all_view: #%d vp [%.4g %.4g %.4g %.4g | %.4g %.4g %.4g %.4g | %.4g %.4g %.4g %.4g | %.4g %.4g %.4g %.4g] v [%.4g %.4g %.4g | %.4g %.4g %.4g | %.4g %.4g %.4g | %.4g %.4g %.4g] c8 %.4g %.4g %.4g",
              g_allIdx, vp[0], vp[1], vp[2], vp[3], vp[4], vp[5], vp[6], vp[7], vp[8], vp[9], vp[10], vp[11], vp[12], vp[13], vp[14], vp[15], vp[16], vp[17], vp[18], vp[20],
              vp[21], vp[22], vp[24], vp[25], vp[26], vp[28], vp[29], vp[30], vp[32], vp[33], vp[34]);
    }
    DWORD zOn = 0, zWrite = 0, zFunc = 0, colour = 0, sten = 0;
    IDirect3DSurface9* ds = nullptr;
    g_dev->GetRenderState(D3DRS_ZENABLE, &zOn), g_dev->GetRenderState(D3DRS_ZWRITEENABLE, &zWrite), g_dev->GetRenderState(D3DRS_ZFUNC, &zFunc);
    g_dev->GetRenderState(D3DRS_COLORWRITEENABLE, &colour), g_dev->GetRenderState(D3DRS_STENCILENABLE, &sten), g_dev->GetDepthStencilSurface(&ds);
    LOG_I("all_depth: #%d%s ds %03X test %lu write %lu func %lu colour %lx stencil %lu", g_allIdx, g_afterFilter ? " after" : "",
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(ds) & 0xFFF), zOn, zWrite, zFunc, colour, sten);
    if (ds) ds->Release();
    LOG_I("all_draw: #%d %s %u rt %03X vs%d w [%.4f %.4f %.4f %.3g | %.4f %.4f %.4f %.3g | %.4f %.4f %.4f %.3g | %.4f %.4f %.4f %.3g]", g_allIdx, kind, prims,
          static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_gameRT0) & 0xFFF), g_vsIds.count(g_curVS) ? g_vsIds[g_curVS] : 0, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8],
          w[9], w[10], w[11], w[12], w[13], w[14], w[15]);
    if (strcmp(kind, "DP") != 0 || !IsPlain(w) || prims > 400) return;
    // built straight in the world: where its corners are
    DWORD z = 0, zw = 0, ab = 0, sb = 0, db = 0, at = 0, cull = 0;
    g_dev->GetRenderState(D3DRS_ZENABLE, &z), g_dev->GetRenderState(D3DRS_ZWRITEENABLE, &zw), g_dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &ab);
    g_dev->GetRenderState(D3DRS_SRCBLEND, &sb), g_dev->GetRenderState(D3DRS_DESTBLEND, &db), g_dev->GetRenderState(D3DRS_ALPHATESTENABLE, &at), g_dev->GetRenderState(D3DRS_CULLMODE, &cull);
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT off = 0, stride = 0;
    if (FAILED(g_dev->GetStreamSource(0, &vb, &off, &stride)) || !vb) return;
    const UINT n = g_dpType == D3DPT_TRIANGLELIST ? prims * 3 : prims + 2;
    if (stride == 32 && g_dpType == D3DPT_TRIANGLELIST) {
        // the game gathers these corners in memory first (pointer at exe+0x177B4B4): who writes them?
        const uintptr_t src = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) + 0x177B4B4) + off + g_dpStart * stride;
        const uintptr_t addrs[4] = {src, src + 4, 0, 0};
        const char* const labels[4] = {"corner x", "corner y", "", ""};
        if (!watch::Active()) watch::Arm(addrs, labels, 4);
        ex_pools::LogCallers("draws", reinterpret_cast<const void* const*>(_AddressOfReturnAddress()));
    }
    void* p = nullptr;
    std::string t;
    if (stride && SUCCEEDED(vb->Lock(off + g_dpStart * stride, stride * n, &p, D3DLOCK_READONLY | D3DLOCK_NOOVERWRITE))) {
        for (UINT v = 0; v < n && t.size() < 2600; ++v) {
            const float* f = reinterpret_cast<const float*>(static_cast<const char*>(p) + v * stride);
            char b[64];
            snprintf(b, sizeof(b), "(%.4f %.4f %.4f) ", f[0], f[1], f[2]);
            t += b;
        }
        vb->Unlock();
    }
    vb->Release();
    LOG_I("all_verts: #%d type %d start %u stride %u z %lu/%lu blend %lu %lu/%lu alphatest %lu cull %lu", g_allIdx, g_dpType, g_dpStart, stride, z, zw, ab, sb, db, at, cull);
    for (size_t i = 0; i < t.size(); i += 850) LOG_I("all_vtx: #%d %s", g_allIdx, t.substr(i, 850).c_str());
}

template <typename F>
HRESULT Route(const char* kind, UINT prims, F draw) {
    const Hud route = Classify();
    if (g_allDump == 2) DumpAll(kind, prims);
    if (g_hideTriangles && prims == static_cast<UINT>(g_hideTriangles)) return D3D_OK;
    if (g_flatDump == 2 && (prims <= 12 || g_afterFilter)) DumpFlat(kind, prims);
    if (IsCinemaBar(kind, prims)) {
        const bool in3D = tabletop::FrameEye() >= 0;
        ++(in3D ? g_bars3D : g_barsFlat);
        if (g_barsOn) camera_hook::NoteCinemaBars();
        if (g_barsOn && in3D) return D3D_OK;  // 3D: not on the panel; the cinema screen comes next picture
    }
    if (route != Hud::NotHud && target_ring::IsRing(g_dev, prims)) {  // BUG-028: at its target, in both eyes' pictures
        EndRedirect();
        target_ring::Saved old;
        target_ring::SetEye(g_dev, old);
        const HRESULT hr = draw();
        target_ring::Restore(g_dev, old);
        return hr;
    }
    if (route != Hud::NotHud) {
        ++g_drawIdx;
        if (g_dumpDraws && route == Hud::Draw) {
            D3DVIEWPORT9 v = g_gameVP;
            DWORD sb = 0, db = 0;
            g_dev->GetRenderState(D3DRS_SRCBLEND, &sb), g_dev->GetRenderState(D3DRS_DESTBLEND, &db);
            float m[32];
            g_dev->GetVertexShaderConstantF(0, m, 8);
            LOG_I("hud_draw: #%d viewport %lu,%lu %lux%lu blend %lu/%lu viewProj [%.4g %.4g %.4g %.4g | %.4g %.4g %.4g %.4g | %.4g %.4g %.4g %.4g | %.4g %.4g %.4g %.4g]", g_drawIdx,
                  v.X, v.Y, v.Width, v.Height, sb, db, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
        }
        if (g_onlyDraw && g_drawIdx != g_onlyDraw) return D3D_OK;
        g_wasFlare = IsFlare(prims);
        if (g_wasFlare) {  // into this eye's own picture
            EndRedirect();
            if (prims == 2 && live_config::Get()->GetBool("dev.ring_log")) {
                float w[16];
                g_dev->GetVertexShaderConstantF(48, w, 4);
                LOG_I("hud_panel: flare eye %d at %.4f %.4f size %.4f", tabletop::FrameEye(), w[12], w[13], w[0]);
            }
            return draw();
        }
    }
    switch (route) {
        case Hud::NotHud:
            if (g_redirected) EndRedirect();
            if (reflections::Hidden() || player_marker::Hidden(g_dev)) return D3D_OK;
            if (g_curVS) g_afterFilter ? target_ring::BeforeFinalFilter(g_dev) : target_ring::BeforeSceneDraw(g_dev);
            reflections::BeforeDraw(g_dev);
            second_eye::BeforeDraw(g_dev);
            if (g_afterFilter) second_eye::BeforeFinalFilter(g_dev);
            return draw();
        case Hud::Skip:
            ++g_skipped;
            return D3D_OK;
        case Hud::Scratch:
            if (!g_redirected) BeginRedirect(true);
            SmallDepthAside();
            MatchAlphaToBlend();
            ++g_skipped;
            return draw();
        case Hud::Draw:
        default:
            if (!g_redirected) BeginRedirect(false);
            SmallDepthAside();
            MatchAlphaToBlend();
            ++g_draws;
            if (g_dumpDraws) DumpDraw(kind, prims);
            if (HRESULT hr = D3D_OK; DrawMapWider(kind, prims, hr)) return hr;
            if (D3DVIEWPORT9 vp{}, old{}; MapViewport(kind, prims, vp, old)) {
                g_setVP(g_dev, &vp);
                const HRESULT hr = draw();
                g_setVP(g_dev, &old);
                static bool said = false;
                if (!said) said = true, LOG_I("hud_panel: minimap found - drawn in its own shape (hud.minimap_shape)");
                return hr;
            }
            if (float m[16], old[16]; WorldIconMatrix(kind, prims, m)) {
                g_dev->GetVertexShaderConstantF(0, old, 4);
                g_dev->SetVertexShaderConstantF(0, m, 4);
                const HRESULT hr = draw();
                g_dev->SetVertexShaderConstantF(0, old, 4);
                static bool said = false;
                if (!said) said = true, LOG_I("hud_panel: an icon built in the world found - drawn with the game's own camera (hud.world_icons_shape)");
                return hr;
            }
            return draw();
    }
}

HRESULT STDMETHODCALLTYPE HCreateVS(IDirect3DDevice9* d, const DWORD* code, IDirect3DVertexShader9** vs) {
    const HRESULT hr = g_createVS(d, code, vs);
    if (SUCCEEDED(hr) && vs) NoteVertexShader(code, *vs);
    return hr;
}
HRESULT STDMETHODCALLTYPE HSetVS(IDirect3DDevice9* d, IDirect3DVertexShader9* vs) {
    g_curVS = vs;
    reflections::SetVertexShader(vs);
    return g_setVS(d, vs);
}
HRESULT(STDMETHODCALLTYPE* g_createPS)(IDirect3DDevice9*, const DWORD*, IDirect3DPixelShader9**) = nullptr;
HRESULT(STDMETHODCALLTYPE* g_setPS)(IDirect3DDevice9*, IDirect3DPixelShader9*) = nullptr;
HRESULT STDMETHODCALLTYPE HCreatePS(IDirect3DDevice9* d, const DWORD* code, IDirect3DPixelShader9** ps) {
    std::vector<uint32_t> buf;
    const DWORD* use = reflections::Rewrite(code, buf);
    HRESULT hr = g_createPS(d, use, ps);
    if (FAILED(hr) && use != code) use = code, hr = g_createPS(d, code, ps);
    if (SUCCEEDED(hr) && ps) reflections::NotePixelShader(code, *ps, use != code), player_marker::NotePixelShader(code, *ps), second_eye::NotePixelShader(code, *ps);
    return hr;
}
HRESULT STDMETHODCALLTYPE HSetPS(IDirect3DDevice9* d, IDirect3DPixelShader9* ps) {
    reflections::SetPixelShader(ps);
    player_marker::SetPixelShader(ps);
    second_eye::OnSetPixelShader(ps);
    return g_setPS(d, ps);
}
HRESULT STDMETHODCALLTYPE HSetRT(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* s) {
    if (i != 0) return g_setRT(d, i, s);
    g_gameRT0 = s;
    g_haveVP = false;  // the device resets the viewport with RT0
    if (g_redirected) {
        if (s == g_redirFrom) return D3D_OK;  // still the HUD phase: stay on our picture
        EndRedirect();
    }
    return g_setRT(d, i, s);
}
HRESULT STDMETHODCALLTYPE HSetRS(IDirect3DDevice9* d, D3DRENDERSTATETYPE s, DWORD v) {
    if (s == D3DRS_DESTBLEND) g_gameDestBlend = v;
    if (s == D3DRS_SRCBLEND) g_gameSrcBlend = v;
    int i;
    if (ForcedIndex(s, i)) {
        g_gameRS[i] = v;
        if (g_redirected) return D3D_OK;
    }
    return g_setRS(d, s, v);
}
HRESULT STDMETHODCALLTYPE HSetVP(IDirect3DDevice9* d, const D3DVIEWPORT9* vp) {
    if (vp) g_gameVP = *vp, g_haveVP = true;
    if (g_redirected && vp && g_back) {  // the game's back-buffer viewport, scaled to our picture
        D3DSURFACE_DESC bd{};
        g_back->GetDesc(&bd);
        D3DVIEWPORT9 v = *vp;
        const UINT w = PanelWidthUsed();
        v.X = (kW - w) / 2 + vp->X * w / bd.Width, v.Width = vp->Width * w / bd.Width;
        v.Y = vp->Y * kH / bd.Height, v.Height = vp->Height * kH / bd.Height;
        return g_setVP(d, &v);
    }
    return g_setVP(d, vp);
}
HRESULT(STDMETHODCALLTYPE* g_clear)(IDirect3DDevice9*, DWORD, const D3DRECT*, DWORD, D3DCOLOR, float, DWORD) = nullptr;
HRESULT STDMETHODCALLTYPE HClear(IDirect3DDevice9* d, DWORD n, const D3DRECT* r, DWORD f, D3DCOLOR c, float z, DWORD st) {
    if (g_flatDump == 2) {
        RECT sc{};
        DWORD on = 0;
        d->GetScissorRect(&sc), d->GetRenderState(D3DRS_SCISSORTESTENABLE, &on);
        LOG_I("flat_clear: rt %03X%s%s flags %lx colour %08lx rects %lu [%ld %ld %ld %ld] scissor %lu [%ld %ld %ld %ld] viewport %lu,%lu %lux%lu",
              static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_gameRT0) & 0xFFF), g_afterFilter ? " after" : "", g_redirected ? " PANEL" : "", f, c, n,
              n && r ? r->x1 : 0, n && r ? r->y1 : 0, n && r ? r->x2 : 0, n && r ? r->y2 : 0, on, sc.left, sc.top, sc.right, sc.bottom,
              g_gameVP.X, g_gameVP.Y, g_gameVP.Width, g_gameVP.Height);
    }
    if (g_allDump == 2) LOG_I("all_clear: before #%d%s flags %lx z %g rects %lu%s", g_allIdx + 1, g_afterFilter ? " after" : "", f, z, n, second_eye::WantsDepth(d, f) ? " - depth taken here" : "");
    if (second_eye::WantsDepth(d, f)) EndRedirect(), second_eye::TakeDepth(d);
    return g_clear(d, n, r, f, c, z, st);
}
// developer check (dev.fake_cinema_bars): draw the game's two cinema bars during
// play, the way it draws them in cutscenes, once a picture before its first HUD draw
bool g_fakeBars = false;
bool g_fakeDone = false;
void DrawFakeBars() {
    if (!g_fakeBars || g_fakeDone || !g_afterFilter || !g_hudRT || g_gameRT0 != g_hudRT) return;
    g_fakeDone = true;
    static IDirect3DVertexBuffer9* vb = nullptr;
    if (!vb) {
        const float y[2][2] = {{1.1f, 0.761f}, {-0.755f, -1.1f}};
        float v[12][5] = {};
        for (int b = 0; b < 2; ++b) {
            const float q[6][2] = {{-1.1f, y[b][0]}, {1.1f, y[b][0]}, {1.1f, y[b][1]}, {1.1f, y[b][1]}, {-1.1f, y[b][1]}, {-1.1f, y[b][0]}};
            for (int i = 0; i < 6; ++i) v[b * 6 + i][0] = q[i][0], v[b * 6 + i][1] = q[i][1];
        }
        void* p = nullptr;
        if (FAILED(g_dev->CreateVertexBuffer(sizeof(v), D3DUSAGE_DYNAMIC, D3DFVF_XYZ | D3DFVF_TEX1, D3DPOOL_DEFAULT, &vb, nullptr))) return;
        if (SUCCEEDED(vb->Lock(0, sizeof(v), &p, 0))) std::memcpy(p, v, sizeof(v)), vb->Unlock();
    }
    IDirect3DStateBlock9* old = nullptr;
    if (FAILED(g_dev->CreateStateBlock(D3DSBT_ALL, &old))) return;
    IDirect3DVertexShader9* const vs = g_curVS;
    D3DMATRIX one{};
    one._11 = one._22 = one._33 = one._44 = 1.0f;
    g_setVS(g_dev, nullptr);
    g_dev->SetPixelShader(nullptr);
    g_dev->SetFVF(D3DFVF_XYZ | D3DFVF_TEX1);
    g_dev->SetTransform(D3DTS_WORLD, &one), g_dev->SetTransform(D3DTS_VIEW, &one), g_dev->SetTransform(D3DTS_PROJECTION, &one);
    g_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE), g_dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    g_dev->SetRenderState(D3DRS_ZENABLE, FALSE), g_dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    g_dev->SetRenderState(D3DRS_TEXTUREFACTOR, 0xFF000000);
    g_dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1), g_dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
    g_dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1), g_dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
    g_dev->SetStreamSource(0, vb, 0, 20);
    g_dev->DrawPrimitive(D3DPT_TRIANGLELIST, 0, 2);  // through our own hook, like the game's
    g_dev->DrawPrimitive(D3DPT_TRIANGLELIST, 6, 2);
    EndRedirect();
    old->Apply();
    old->Release();
    g_curVS = vs;
}

HRESULT STDMETHODCALLTYPE HDP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT s, UINT c) {
    if (g_fakeBars) DrawFakeBars();
    g_dpStart = s;
    g_dpType = t;
    return Route("DP", c, [&] { return g_dp(d, t, s, c); });
}
HRESULT STDMETHODCALLTYPE HDIP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT b, UINT mi, UINT nv, UINT si, UINT c) {
    const HRESULT hr = Route("DIP", c, [&] { return g_dip(d, t, b, mi, nv, si, c); });
    return hr;
}
HRESULT STDMETHODCALLTYPE HDPUP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT c, const void* p, UINT st) {
    return Route("DPUP", c, [&] { return g_dpup(d, t, c, p, st); });
}
HRESULT STDMETHODCALLTYPE HDIPUP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT mi, UINT nv, UINT c, const void* ix,
                                 D3DFORMAT f, const void* v, UINT st) {
    return Route("DIPUP", c, [&] { return g_dipup(d, t, mi, nv, c, ix, f, v, st); });
}

bool Hook(void** vt, int slot, void* detour, void** orig) {
    return MH_CreateHook(vt[slot], detour, orig) == MH_OK && MH_EnableHook(vt[slot]) == MH_OK;
}

}  // namespace

bool OwnsIndexedDraw() { return g_dipHooked; }

HRESULT FilterViewport(IDirect3DDevice9* d, const D3DVIEWPORT9* vp,
                       HRESULT(STDMETHODCALLTYPE* real)(IDirect3DDevice9*, const D3DVIEWPORT9*)) {
    g_setVP = real;
    if (!g_on) return real(d, vp);
    return HSetVP(d, vp);
}

// The Hobbit: the names inside each new vertex shader with no camera input
// (2D drawing), to find its HUD shader - first 40 such shaders.
void LogFlatShader(const DWORD* code, IDirect3DVertexShader9* vs) {
    size_t n = 0;
    while (n < 4096 && code[n] != 0x0000FFFF) ++n;
    const char* b = reinterpret_cast<const char*>(code);
    const size_t len = n * 4;
    std::string names;
    for (size_t i = 0; i < len;) {
        size_t j = i;
        while (j < len && b[j] >= 0x20 && b[j] < 0x7F) ++j;
        if (j - i >= 3 && names.size() < 400 && std::memcmp(b + i, "Microsoft", 9) != 0 && std::memcmp(b + i, "CTAB", 4) != 0)
            names.append(b + i, j - i).append(" ");
        i = j + 1;
    }
    char head[32];
    snprintf(head, sizeof(head), "(%zu words) ", n);
    if (names.find("g_MainFilterVS") != std::string::npos && g_filterCount < kFilters) {
        g_filterVS[g_filterCount++] = vs;
        LOG_I("hud_panel: the game's final filter shader found (%d) - the HUD is drawn after it", g_filterCount);
    }
    g_vsNames[vs] = head + names;
    g_vsIds[vs] = static_cast<int>(g_vsIds.size()) + 1;
}

void NoteVertexShader(const unsigned long* code, IDirect3DVertexShader9* vs) {
    reflections::NoteVertexShader(reinterpret_cast<const DWORD*>(code), vs);
    if (vs && code) LogFlatShader(reinterpret_cast<const DWORD*>(code), vs);
    if (!vs || !code || !IsHudShader(reinterpret_cast<const DWORD*>(code))) return;
    for (int i = 0; i < g_hudVSCount; ++i)
        if (g_hudVS[i] == vs) return;
    if (g_hudVSCount < 8) {
        g_hudVS[g_hudVSCount++] = vs;  // the game keeps these for its whole run
        LOG_I("hud_panel: the game's HUD sprite shader found (%d)", g_hudVSCount);
    }
}

void Install(IDirect3DDevice9* dev, bool deviceIsEx, bool reconInstalled) {
    if (!deviceIsEx) {
        LOG_I("hud_panel: off - needs the D3D9Ex device (vr.d3d9ex)");
        return;
    }
    if (reconInstalled) {
        LOG_I("hud_panel: off - diagnostics.recon uses the same device hooks");
        return;
    }
    g_dev = dev;
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(HudShare),
                                    L"Local\\LegoHobbitVR_HUD");
    if (map) g_share = static_cast<HudShare*>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(HudShare)));
    if (!g_share) {
        LOG_E("hud_panel: no shared memory for the host (%lu)", GetLastError());
        return;
    }
    std::memset(g_share, 0, sizeof(HudShare));
    for (int i = 0; i < 2; ++i) {
        HANDLE h = nullptr;
        if (FAILED(dev->CreateTexture(kW, kH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g_tex[i], &h)) ||
            FAILED(g_tex[i]->GetSurfaceLevel(0, &g_surf[i]))) {
            LOG_E("hud_panel: could not make the shared HUD picture");
            return;
        }
        g_share->handle[i] = reinterpret_cast<uintptr_t>(h);
    }
    if (FAILED(dev->CreateRenderTarget(kW, kH, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &g_scratch, nullptr)))
        g_scratch = nullptr;  // then the right eye skips the HUD as before
    const auto cfg = live_config::Get();
    g_share->width = kW, g_share->height = kH;
    g_share->published = -1;
    g_share->distance = static_cast<float>(cfg->GetFloat("hud.panel_distance"));
    g_share->panelWidth = static_cast<float>(cfg->GetFloat("hud.panel_width"));
    g_share->drop = static_cast<float>(cfg->GetFloat("hud.panel_drop"));
    g_share->version = 1;
    MemoryBarrier();
    g_share->magic = kMagic;

    void** vt = *reinterpret_cast<void***>(dev);
    int n = 0;
    // CreateVertexShader: ours, or the stutter probe's (it forwards to NoteVertexShader)
    const bool ownCreate = Hook(vt, 91, reinterpret_cast<void*>(&HCreateVS), reinterpret_cast<void**>(&g_createVS));
    Hook(vt, 106, reinterpret_cast<void*>(&HCreatePS), reinterpret_cast<void**>(&g_createPS));  // or the stutter probe's
    Hook(vt, 43, reinterpret_cast<void*>(&HClear), reinterpret_cast<void**>(&g_clear));
    Hook(vt, 107, reinterpret_cast<void*>(&HSetPS), reinterpret_cast<void**>(&g_setPS));
    n += Hook(vt, 92, reinterpret_cast<void*>(&HSetVS), reinterpret_cast<void**>(&g_setVS));
    n += Hook(vt, 37, reinterpret_cast<void*>(&HSetRT), reinterpret_cast<void**>(&g_setRT));
    n += Hook(vt, 57, reinterpret_cast<void*>(&HSetRS), reinterpret_cast<void**>(&g_setRS));
    // SetViewport: The Hobbit's own hook (render/d3d9_hooks.cpp) always holds it
    // and passes every call through FilterViewport below.
    n += Hook(vt, 81, reinterpret_cast<void*>(&HDP), reinterpret_cast<void**>(&g_dp));
    g_dipHooked = Hook(vt, 82, reinterpret_cast<void*>(&HDIP), reinterpret_cast<void**>(&g_dip));
    n += g_dipHooked;
    n += Hook(vt, 83, reinterpret_cast<void*>(&HDPUP), reinterpret_cast<void**>(&g_dpup));
    n += Hook(vt, 84, reinterpret_cast<void*>(&HDIPUP), reinterpret_cast<void**>(&g_dipup));
    g_on = n == 7;
    if (g_on)
        LOG_I("hud_panel: on - the 2D HUD goes on a panel in the room while the headset view is on (hud.panel, live); new shaders seen via %s",
              ownCreate ? "its own hook" : "the stutter probe");
    else
        LOG_E("hud_panel: only %d of 7 device hooks - off", n);
}

void OnPresentStart() {
    if (!g_on) return;
    EndRedirect();
    // The Hobbit survey: every 10 s, which shaders drew the last (up to 48)
    // things onto the screen before it was shown - the HUD is drawn last.
    g_afterFilter = false, g_hudRT = nullptr;
    static DWORD last = 0;
    const DWORD t = GetTickCount();
    if (g_survey && g_tailN) {
        std::string seq;
        std::map<int, IDirect3DVertexShader9*> seen;
        for (unsigned i = 0; i < g_tailN;) {
            unsigned j = i;
            while (j < g_tailN && g_tail[j] == g_tail[i] && g_tailRT[j] == g_tailRT[i]) ++j;
            const int id = g_vsIds.count(g_tail[i]) ? g_vsIds[g_tail[i]] : 0;
            seen[id] = g_tail[i];
            D3DSURFACE_DESC rd{};
            if (g_tailRT[i]) g_tailRT[i]->GetDesc(&rd);
            char part[64];
            snprintf(part, sizeof(part), "vs%d x%u ->%s%ux%u@%03X | ", id, j - i, g_tailRT[i] == g_back ? "SCREEN " : "",
                     rd.Width, rd.Height, static_cast<unsigned>(reinterpret_cast<uintptr_t>(g_tailRT[i]) & 0xFFF));
            seq += part;
            i = j;
        }
        LOG_I("hud_panel: last draws this frame: %s", seq.c_str());
        for (auto& kv : seen)
            LOG_I("hud_panel:   vs%d = %s", kv.first, g_vsNames.count(kv.second) ? g_vsNames[kv.second].c_str() : "(made before the mod)");
    }
    g_tailN = 0;
    g_survey = t - last >= 10000 && live_config::Get()->GetBool("diagnostics.recon");  // survey: diagnostics only
    if (g_survey) last = t;
}

void OnPresent() {
    if (!g_on) return;
    EndRedirect();
    g_flag = live_config::Get()->GetBool("hud.panel");
    g_rightScratch = live_config::Get()->GetBool("hud.panel_right_eye_draw");
    g_barsOn = live_config::Get()->GetBool("cutscene.bars_detect");
    g_mapOn = live_config::Get()->GetBool("hud.minimap_shape");
    g_allFilters = live_config::Get()->GetBool("hud.ring_world_panel");
    g_worldIcons = live_config::Get()->GetBool("hud.world_icons_shape");
    g_flareOn = live_config::Get()->GetBool("hud.flare_in_world");
    const auto cfg = live_config::Get();
    g_show = cfg->GetBool("hud.panel_show");
    g_share->distance = static_cast<float>(cfg->GetFloat("hud.panel_distance"));  // the headset program reads these every frame
    g_share->panelWidth = static_cast<float>(cfg->GetFloat("hud.panel_width"));
    g_share->drop = static_cast<float>(cfg->GetFloat("hud.panel_drop"));
    const int eye = tabletop::FrameEye();  // the eye of the frame just finished
    const bool pairInOne = tabletop::FramePairInOne() || tabletop::FrameHudAside();  // one picture is all there is
    g_share->screen = (tabletop::MovieActive() || tabletop::FrameHudAside() ? 1u : 0u) | (tabletop::CinemaPlay() ? 2u : 0u);
    if (eye == 0 || pairInOne) {
        if (g_captured) g_dumpDraws = 0;
        if (g_captured) g_pending = true, g_pendingBuf = g_write;
    }
    if (eye == 1 || pairInOne) {
        // xr_bridge has just published this pair, waiting for the GPU: the
        // left eye's HUD picture is finished too
        if (g_pending) {
            g_share->published = g_pendingBuf;
            InterlockedIncrement64(&g_share->generation);
            g_write ^= 1;
        }
        g_share->visible = g_pending && g_show ? 1 : 0;
        g_pending = false;
    } else if (eye != 0) {
        g_share->visible = 0;
        g_pending = false;
    }
    g_captured = false;
    g_drawIdx = 0;
    g_fakeDone = false, g_fakeBars = cfg->GetBool("dev.fake_cinema_bars");
    g_onlyDraw = cfg->GetInt("dev.hud_only_draw");
    g_hideTriangles = cfg->GetInt("dev.hide_triangles");
    static DWORD logTick = 0;
    const DWORD t = GetTickCount();
    if (t - logTick >= 10000) {
        logTick = t;
        LOG_I("hud_panel: last 10 s %ld HUD draws on the panel, %ld right eye (%s), %d HUD shaders known, panel %s",
              g_draws, g_skipped, g_rightScratch && g_scratch ? "drawn unseen" : "skipped", g_hudVSCount, g_share->visible ? "shown" : "hidden");
        g_draws = g_skipped = 0;
        if (g_bars3D || g_barsFlat)
            LOG_I("hud_panel: cinema bars drawn: %ld on the flat screen, %ld in 3D (%s)", g_barsFlat, g_bars3D, g_barsOn ? "kept off the panel" : "on the panel");
        g_bars3D = g_barsFlat = 0;
    }
    if (g_flatDump) g_flatDump = g_flatDump == 1 ? 2 : 0;
    watch::OnPresent();
    if (g_allDump) g_allDump = g_allDump == 1 ? 2 : 0, g_allIdx = 0;
    static DWORD drawsTick = 0;
    if (cfg->GetBool("diagnostics.recon") && t - drawsTick >= 100) {
        drawsTick = t;
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        if (wchar_t* sl = wcsrchr(path, L'\\')) {
            wcscpy_s(sl + 1, MAX_PATH - (sl + 1 - path), L"lhobvr_draws");
            if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) DeleteFileW(path), g_flatDump = 1;
            wcscpy_s(sl + 1, MAX_PATH - (sl + 1 - path), L"lhobvr_alldraws");
            if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) DeleteFileW(path), g_allDump = 1;
        }
    }
    // developer check: lhobvr_hudshot -> lhobvr_hud.bmp (the newest HUD picture, 32-bit with alpha)
    static DWORD shotTick = 0;
    if (t - shotTick >= 500 && g_share->published >= 0) {
        shotTick = t;
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        if (wchar_t* sl = wcsrchr(path, L'\\')) {
            wcscpy_s(sl + 1, MAX_PATH - (sl + 1 - path), L"lhobvr_hudshot");
            if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileW(path);
                if (cfg->GetBool("diagnostics.recon")) g_dumpDraws = 1;
                IDirect3DSurface9* sys = nullptr;
                if (SUCCEEDED(g_dev->CreateOffscreenPlainSurface(kW, kH, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
                    SUCCEEDED(g_dev->GetRenderTargetData(g_surf[g_share->published], sys))) {
                    D3DLOCKED_RECT r{};
                    if (SUCCEEDED(sys->LockRect(&r, nullptr, D3DLOCK_READONLY))) {
                        wcscpy_s(sl + 1, MAX_PATH - (sl + 1 - path), L"lhobvr_hud.bmp");
                        FILE* f = nullptr;
                        if (_wfopen_s(&f, path, L"wb") == 0 && f) {
                            BITMAPFILEHEADER fh{};
                            BITMAPINFOHEADER ih{};
                            ih.biSize = sizeof(ih), ih.biWidth = kW, ih.biHeight = -static_cast<LONG>(kH);
                            ih.biPlanes = 1, ih.biBitCount = 32, ih.biCompression = BI_RGB;
                            fh.bfType = 0x4D42, fh.bfOffBits = sizeof(fh) + sizeof(ih);
                            fh.bfSize = fh.bfOffBits + kW * kH * 4;
                            fwrite(&fh, sizeof(fh), 1, f), fwrite(&ih, sizeof(ih), 1, f);
                            for (UINT y = 0; y < kH; ++y) fwrite(static_cast<char*>(r.pBits) + y * r.Pitch, 4, kW, f);
                            fclose(f);
                            LOG_I("hud_panel: HUD picture saved to lhobvr_hud.bmp");
                        }
                        sys->UnlockRect();
                    }
                }
                if (sys) sys->Release();
            }
        }
    }
    // back buffer for the next frame
    IDirect3DSurface9* b = nullptr;
    if (SUCCEEDED(g_dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &b)) && b) {
        g_back = b;
        b->Release();  // the swap chain keeps it alive
    }
}

}  // namespace lhobvr::hud_panel
