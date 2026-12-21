// Stage 0 Direct3D 9 hooks.
// Direct3DCreate9 (our export) -> real IDirect3D9 -> hook CreateDevice ->
// hook the device's Present + Reset. In Present we draw a small blinking
// square (features.stage0_marker) as visible proof the mod is inside the game,
// and log a one-line smoke test after ~10 s.
//
// Hooks patch the shared d3d9 code (via MinHook), so they apply to every
// device; we only create them once.
#include <windows.h>
#include <d3d9.h>

#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

#include "core/config.h"
#include "core/entry.h"
#include "core/status.h"
#include "core/system_d3d9.h"
#include "diagnostics/crash_log.h"
#include "diagnostics/frame_grab.h"
#include "diagnostics/frame_stats.h"
#include "diagnostics/mem_scan.h"
#include "diagnostics/log.h"
#include "input/xinput_hook.h"
#include "render/camera_hook.h"
#include "render/viewports.h"

namespace {

// vtable slots (from d3d9.h interface order)
constexpr int kD3D9_CreateDevice = 16;
constexpr int kDevice_Reset = 16;
constexpr int kDevice_Present = 17;
constexpr int kDevice_SetViewport = 47;

using CreateDevice_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD,
                                                   D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
using Reset_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using Present_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND,
                                              const RGNDATA*);

using SetViewport_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const D3DVIEWPORT9*);
SetViewport_t g_realSetViewport = nullptr;

// Viewports the game sets in a frame (recon; the game draws a letterboxed
// picture, so "the picture" is not the whole back buffer). Present thread only
// reads after the frame; small races only affect a log line.
struct VpSeen {
    DWORD x, y, w, h;
    unsigned count;
};
VpSeen g_vp[8];
unsigned g_vpCount = 0;
VpSeen g_vpLast[8];
unsigned g_vpLastCount = 0;

HRESULT STDMETHODCALLTYPE HookSetViewport(IDirect3DDevice9* dev, const D3DVIEWPORT9* vp) {
    if (vp) {
        unsigned i = 0;
        for (; i < g_vpCount; ++i)
            if (g_vp[i].x == vp->X && g_vp[i].y == vp->Y && g_vp[i].w == vp->Width && g_vp[i].h == vp->Height) break;
        if (i < g_vpCount)
            ++g_vp[i].count;
        else if (g_vpCount < 8)
            g_vp[g_vpCount++] = {vp->X, vp->Y, vp->Width, vp->Height, 1};
    }
    return g_realSetViewport(dev, vp);
}

DWORD g_bbW = 0, g_bbH = 0;
SRWLOCK g_picLock = SRWLOCK_INIT;
unsigned g_picX = 0, g_picY = 0, g_picW = 0, g_picH = 0;

void NoteViewportsAtPresent(bool log) {
    // The picture area (see render/viewports.h).
    unsigned best = ~0u;
    for (unsigned i = 0; i < g_vpCount; ++i)
        if (g_vp[i].w == g_bbW && g_vp[i].h < g_bbH && g_vp[i].h * 2 > g_bbH &&
            (best == ~0u || g_vp[i].count > g_vp[best].count))
            best = i;
    AcquireSRWLockExclusive(&g_picLock);
    if (best != ~0u)
        g_picX = g_vp[best].x, g_picY = g_vp[best].y, g_picW = g_vp[best].w, g_picH = g_vp[best].h;
    else
        g_picX = 0, g_picY = 0, g_picW = g_bbW, g_picH = g_bbH;
    ReleaseSRWLockExclusive(&g_picLock);

    bool changed = g_vpCount != g_vpLastCount;
    for (unsigned i = 0; !changed && i < g_vpCount; ++i)
        changed = g_vp[i].x != g_vpLast[i].x || g_vp[i].y != g_vpLast[i].y || g_vp[i].w != g_vpLast[i].w ||
                  g_vp[i].h != g_vpLast[i].h;
    if (changed && log) {
        char line[512];
        int n = snprintf(line, sizeof(line), "recon: %u viewports this frame:", g_vpCount);
        for (unsigned i = 0; i < g_vpCount && n < 480; ++i)
            n += snprintf(line + n, sizeof(line) - n, " [%lu,%lu %lux%lu x%u]", g_vp[i].x, g_vp[i].y, g_vp[i].w, g_vp[i].h,
                          g_vp[i].count);
        LOG_I("%s", line);
    }
    memcpy(g_vpLast, g_vp, sizeof(g_vp));
    g_vpLastCount = g_vpCount;
    g_vpCount = 0;
}

CreateDevice_t g_realCreateDevice = nullptr;
Reset_t g_realReset = nullptr;
Present_t g_realPresent = nullptr;

std::atomic<uint32_t> g_deviceHooked{0}, g_frames{0}, g_markers{0}, g_resets{0};
DWORD g_firstFrameTick = 0;
bool g_smokeLogged = false;
bool g_markerFailLogged = false;

void* VtableSlot(void* comObject, int index) { return (*reinterpret_cast<void***>(comObject))[index]; }

bool Hook(void* target, void* detour, void** original, const char* name) {
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK && s != MH_ERROR_ALREADY_CREATED) {
        LOG_E("hook %s failed: %s", name, MH_StatusToString(s));
        return false;
    }
    LOG_I("hook %s installed at %p", name, target);
    return true;
}

void LogPresentParams(const char* what, const D3DPRESENT_PARAMETERS* pp) {
    if (!pp) return;
    LOG_I("%s: %ux%u fmt=%d windowed=%d buffers=%u swap=%d msaa=%d/%lu refresh=%u interval=0x%X", what,
          pp->BackBufferWidth, pp->BackBufferHeight, pp->BackBufferFormat, pp->Windowed,
          pp->BackBufferCount, pp->SwapEffect, pp->MultiSampleType, pp->MultiSampleQuality,
          pp->FullScreen_RefreshRateInHz, pp->PresentationInterval);
    if (pp->MultiSampleType != D3DMULTISAMPLE_NONE)
        LOG_I("multisampling is on");
}

// render.no_vsync: the headset sets the pace in VR, and speed can only be
// measured when the monitor does not hold the game back.
// render.flat_vsync (BUG-003): the game creates its device with vsync off even
// when its own setting says on, and switches it on and off later. Off, it draws
// about 72 pictures a second on a 60 Hz screen: uneven motion. "on" keeps one
// picture per screen refresh. render.no_vsync wins (speed tests, VR).
void ApplyOverrides(D3DPRESENT_PARAMETERS* pp) {
    if (!pp) return;
    const auto cfg = lhobvr::live_config::Get();
    if (cfg->GetBool("render.no_vsync")) {
        if (pp->PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE) return;
        LOG_I("render.no_vsync: interval 0x%X -> immediate", pp->PresentationInterval);
        pp->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
        return;
    }
    if (cfg->GetString("render.flat_vsync") == "on" && pp->PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE) {
        LOG_I("render.flat_vsync: the game asked for vsync off -> kept on (interval one)");
        pp->PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    }
}

// Draw a 24x24 square at (8,8) on the back buffer, blinking green twice a second.
// ColorFill writes straight to the finished picture. Clear does not: it is cut
// off by the game's viewport and scissor, which hid the square (BUG-001), and on
// this game's PURE device those states cannot be read back reliably to restore.
void DrawMarker(IDirect3DDevice9* dev) {
    IDirect3DSurface9* backBuffer = nullptr;
    HRESULT hr = dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer);
    if (SUCCEEDED(hr)) {
        D3DSURFACE_DESC d{};
        backBuffer->GetDesc(&d);
        const LONG side = (std::max)(24L, static_cast<LONG>(d.Height / 20));
        const RECT r{8, 8, 8 + side, 8 + side};
        const bool on = (GetTickCount() / 500) % 2 == 0;
        hr = dev->ColorFill(backBuffer, &r, on ? D3DCOLOR_XRGB(0, 230, 60) : D3DCOLOR_XRGB(0, 90, 25));
        backBuffer->Release();
    }
    if (SUCCEEDED(hr)) {
        if (++g_markers == 1) LOG_I("marker: first square filled");
    } else if (!g_markerFailLogged) {
        g_markerFailLogged = true;
        LOG_W("marker: fill failed 0x%08lX - no square", hr);
    }
}

HRESULT STDMETHODCALLTYPE HookPresent(IDirect3DDevice9* dev, const RECT* src, const RECT* dst, HWND wnd,
                                      const RGNDATA* dirty) {
    LARGE_INTEGER modStart, modEnd, qpf;
    QueryPerformanceCounter(&modStart);
    lhobvr::frame_stats::BeforePresent(dev);
    const uint32_t frame = ++g_frames;
    if (frame == 1) {
        g_firstFrameTick = GetTickCount();
        LOG_I("first frame presented");
    }
    const auto cfg = lhobvr::live_config::Get();
    {
        IDirect3DSurface9* bb = nullptr;
        if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) {
            D3DSURFACE_DESC d{};
            bb->GetDesc(&d);
            g_bbW = d.Width, g_bbH = d.Height;
            bb->Release();
        }
    }
    NoteViewportsAtPresent(cfg->GetBool("diagnostics.recon"));
    if (cfg->GetBool("diagnostics.recon")) {
        lhobvr::mem_scan::OnPresent();
        lhobvr::mem_scan::DrawPointMarker(dev);  // shows in frame grabs on purpose
    }
    lhobvr::frame_grab::OnPresent(dev);  // before the marker: a clean picture of the game
    if (cfg->GetBool("features.stage0_marker")) DrawMarker(dev);
    lhobvr::frame_grab::OnPresent(dev, true);
    lhobvr::xinput_hook::OnPresent();
    lhobvr::camera_hook::OnPresent();

    if (!g_smokeLogged && GetTickCount() - g_firstFrameTick > 10000) {
        g_smokeLogged = true;
        LOG_I("SMOKE: proxy=ok mode=ACTIVE device_hooked=%u frames=%u markers=%u flags=loaded "
              "xr_runtime=n/a(stage2) controllers=n/a(stage3) assertions=none",
              g_deviceHooked.load(), frame, g_markers.load());
    }
    QueryPerformanceCounter(&modEnd);
    QueryPerformanceFrequency(&qpf);
    lhobvr::frame_stats::AddModMs((modEnd.QuadPart - modStart.QuadPart) * 1000.0 / qpf.QuadPart);
    const HRESULT hr = g_realPresent(dev, src, dst, wnd, dirty);
    lhobvr::frame_stats::AfterPresent(dev);
    return hr;
}

HRESULT STDMETHODCALLTYPE HookReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    ++g_resets;
    LogPresentParams("Reset", pp);
    lhobvr::frame_stats::OnDeviceLost();
    ApplyOverrides(pp);
    const HRESULT hr = g_realReset(dev, pp);
    LOG_I("Reset -> 0x%08lX", hr);
    return hr;
}

HRESULT STDMETHODCALLTYPE HookCreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND focus,
                                           DWORD flags, D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
    LogPresentParams("CreateDevice", pp);
    ApplyOverrides(pp);
    LOG_I("CreateDevice: adapter=%u type=%d flags=0x%08lX%s", adapter, type, flags,
          (flags & D3DCREATE_PUREDEVICE) ? " (PURE device)" : "");
    const HRESULT hr = g_realCreateDevice(d3d, adapter, type, focus, flags, pp, out);
    LOG_I("CreateDevice -> 0x%08lX device=%p", hr, (SUCCEEDED(hr) && out) ? *out : nullptr);
    if (SUCCEEDED(hr) && out && *out && !g_realPresent) {
        bool ok = Hook(VtableSlot(*out, kDevice_Present), reinterpret_cast<void*>(&HookPresent),
                       reinterpret_cast<void**>(&g_realPresent), "IDirect3DDevice9::Present");
        ok &= Hook(VtableSlot(*out, kDevice_SetViewport), reinterpret_cast<void*>(&HookSetViewport),
                   reinterpret_cast<void**>(&g_realSetViewport), "IDirect3DDevice9::SetViewport");
        ok &= Hook(VtableSlot(*out, kDevice_Reset), reinterpret_cast<void*>(&HookReset),
                   reinterpret_cast<void**>(&g_realReset), "IDirect3DDevice9::Reset");
        g_deviceHooked = ok ? 1 : 0;
        lhobvr::xinput_hook::Install();
        lhobvr::camera_hook::Install();
        lhobvr::crash_log::Install();
    }
    return hr;
}

}  // namespace

extern "C" IDirect3D9* WINAPI LhobDirect3DCreate9(UINT sdkVersion) {
    lhobvr::entry::EnsureStarted();
    using Create_t = IDirect3D9*(WINAPI*)(UINT);
    static const auto real = reinterpret_cast<Create_t>(lhobvr::SystemD3D9Proc("Direct3DCreate9"));
    if (!real) {
        LOG_E("system d3d9.dll Direct3DCreate9 not found (error %lu)", lhobvr::SystemD3D9LoadError());
        SetLastError(lhobvr::SystemD3D9LoadError());
        return nullptr;
    }
    IDirect3D9* d3d = real(sdkVersion);
    LOG_I("Direct3DCreate9(sdk=%u) -> %p", sdkVersion, d3d);
    if (d3d && lhobvr::entry::GetMode() == lhobvr::entry::Mode::Active && !g_realCreateDevice) {
        Hook(VtableSlot(d3d, kD3D9_CreateDevice), reinterpret_cast<void*>(&HookCreateDevice),
             reinterpret_cast<void**>(&g_realCreateDevice), "IDirect3D9::CreateDevice");
    }
    return d3d;
}

extern "C" void __stdcall LhobVr_GetStatus(LhobVrStatus* out) {
    if (!out) return;
    *out = {};
    out->size = sizeof(LhobVrStatus);
    out->active = lhobvr::entry::GetMode() == lhobvr::entry::Mode::Active ? 1 : 0;
    out->deviceHooked = g_deviceHooked;
    out->framesPresented = g_frames;
    out->markersDrawn = g_markers;
    out->resets = g_resets;
}

namespace lhobvr::viewports {
bool Picture(unsigned& x, unsigned& y, unsigned& w, unsigned& h) {
    AcquireSRWLockShared(&g_picLock);
    x = g_picX, y = g_picY, w = g_picW, h = g_picH;
    ReleaseSRWLockShared(&g_picLock);
    return w != 0 && h != 0;
}
}  // namespace lhobvr::viewports
