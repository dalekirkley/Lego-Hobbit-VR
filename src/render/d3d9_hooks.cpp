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
#include "diagnostics/sleep_watch.h"
#include "diagnostics/slow_frame.h"
#include "core/load_cap.h"
#include "diagnostics/hitch_probe.h"
#include "core/entry.h"
#include "core/status.h"
#include "core/game_settings.h"
#include "core/system_d3d9.h"
#include "core/time_scale.h"
#include "diagnostics/crash_log.h"
#include "diagnostics/frame_grab.h"
#include "diagnostics/frame_stats.h"
#include "diagnostics/mem_scan.h"
#include "diagnostics/log.h"
#include "input/xinput_hook.h"
#include "render/second_eye.h"
#include "render/camera_hook.h"
#include "render/ex_pools.h"
#include "input/cutscene_ff.h"
#include "render/hud_panel.h"
#include "render/player_marker.h"
#include "render/target_ring.h"
#include "render/reflections.h"
#include "render/ribbons.h"
#include "render/osd.h"
#include "ui/vr_options.h"
#include "render/tabletop.h"
#include <cmath>
#include "render/motion_bars.h"
#include "render/vignette.h"
#include "render/viewports.h"
#include "vr/xr_bridge.h"
#include "audio/audio_clock.h"
#include "diagnostics/gpu_time.h"

namespace {

// vtable slots (from d3d9.h interface order)
constexpr int kD3D9_CreateDevice = 16;
constexpr int kDevice_Reset = 16;
constexpr int kDevice_Present = 17;
constexpr int kDevice_SetViewport = 47;
constexpr int kDevice_TestCooperativeLevel = 3;
constexpr int kD3D9_GetAdapterModeCount = 6, kD3D9_EnumAdapterModes = 7, kD3D9_GetAdapterDisplayMode = 8;

bool g_d3dIsEx = false;        // vr.d3d9ex: the game got an IDirect3D9Ex object
bool g_deviceIsEx = false;     // ...and its device was made with CreateDeviceEx
D3DPRESENT_PARAMETERS g_pp{};  // the mode the device is in now
bool g_havePP = false;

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
    lhobvr::gpu_time::OnFirstWork(dev);  // diagnostics.gpu_spikes: the frame's first work
    lhobvr::xr_bridge::PollPublish();    // vr.publish_when_ready: called many times a frame
    if (vp) {
        unsigned i = 0;
        for (; i < g_vpCount; ++i)
            if (g_vp[i].x == vp->X && g_vp[i].y == vp->Y && g_vp[i].w == vp->Width && g_vp[i].h == vp->Height) break;
        if (i < g_vpCount)
            ++g_vp[i].count;
        else if (g_vpCount < 8)
            g_vp[g_vpCount++] = {vp->X, vp->Y, vp->Width, vp->Height, 1};
    }
    return lhobvr::hud_panel::FilterViewport(dev, vp, g_realSetViewport);  // hud.panel scales it while drawing the HUD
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
// VR (Stage 2, inside the game): the headset sets the pace - one eye per game
// frame, 72 Hz -> 144 game frames a second - so the monitor's vsync is off.
// The picture is the headset's size (game_settings), which no monitor mode
// has, so the game runs in a window; the mode hooks below offer that size.
bool VrOn() {
    return lhobvr::live_config::Get()->GetBool("features.vr_enabled") && lhobvr::game_settings::InGame();
}

// The game believes it runs full screen, where Direct3D shows its window. When
// the mod switches the device to a window (VR, render.force_windowed) nobody
// shows it: the window stays hidden, so it never gets keyboard or gamepad focus
// (Steam Input sends the pad only to the window in front) and cannot be
// clicked (BUG-005). vr.show_game_window shows it, fits it on its monitor at
// the picture's shape (the picture itself stays full size) and brings it to the
// front.
bool g_madeWindowed = false;
HWND g_gameWnd = nullptr;
int g_frontState = -1;  // -1 unknown, 0 not in front, 1 in front

void ShowGameWindow(HWND wnd, const D3DPRESENT_PARAMETERS* pp) {
    if (!wnd || !pp || !g_madeWindowed) return;
    g_gameWnd = wnd;
    if (!lhobvr::live_config::Get()->GetBool("vr.show_game_window")) {
        LOG_I("vr.show_game_window off: the game window stays %s", IsWindowVisible(wnd) ? "as the game left it" : "hidden");
        return;
    }
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(wnd, MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT work = mi.rcWork;
    const LONG style = GetWindowLongW(wnd, GWL_STYLE), exStyle = GetWindowLongW(wnd, GWL_EXSTYLE);
    RECT frame{0, 0, 0, 0};
    AdjustWindowRectEx(&frame, static_cast<DWORD>(style), FALSE, static_cast<DWORD>(exStyle));
    const double maxW = 0.9 * (work.right - work.left) - (frame.right - frame.left);
    const double maxH = 0.9 * (work.bottom - work.top) - (frame.bottom - frame.top);
    const double aspect = pp->BackBufferHeight ? double(pp->BackBufferWidth) / pp->BackBufferHeight : 16.0 / 9.0;
    int cw = int(maxW), ch = int(maxW / aspect);
    if (ch > maxH) ch = int(maxH), cw = int(maxH * aspect);
    const int ww = cw + (frame.right - frame.left), wh = ch + (frame.bottom - frame.top);
    const int x = work.left + ((work.right - work.left) - ww) / 2, y = work.top + ((work.bottom - work.top) - wh) / 2;
    SetWindowPos(wnd, HWND_TOP, x, y, ww, wh, SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
    ShowWindow(wnd, SW_SHOWNORMAL);
    bool front = SetForegroundWindow(wnd) != FALSE;
    if (!front) {  // Windows refuses unless our thread shares input with the window in front
        const DWORD fg = GetWindowThreadProcessId(GetForegroundWindow(), nullptr), me = GetCurrentThreadId();
        if (fg && fg != me && AttachThreadInput(me, fg, TRUE)) {
            BringWindowToTop(wnd);
            front = SetForegroundWindow(wnd) != FALSE;
            AttachThreadInput(me, fg, FALSE);
        }
    }
    LOG_I("vr.show_game_window: game window shown at %d,%d %dx%d on the monitor; brought to the front: %s", x, y, ww, wh,
          front ? "yes" : "no (Windows refused - click it once)");
}

// Logs when the game window gains or loses the front: without it, the gamepad
// (through Steam Input) and keyboard do not reach the game.
void WatchFront() {
    static unsigned n = 0;
    if (!g_gameWnd || (++n % 30) != 0) return;
    const HWND fg = GetForegroundWindow();
    const int now = (fg == g_gameWnd) ? 1 : 0;
    if (now == g_frontState) return;
    g_frontState = now;
    if (now) {
        LOG_I("game window is in front (gamepad and keyboard reach the game)");
    } else {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        wchar_t cls[64] = L"";
        if (fg) GetClassNameW(fg, cls, 64);
        LOG_W("game window is NOT in front (front: process %lu, class %ls) - gamepad and keyboard may not reach the game",
              pid, cls);
    }
}

void ApplyOverrides(D3DPRESENT_PARAMETERS* pp) {
    if (!pp) return;
    const auto cfg = lhobvr::live_config::Get();
    if (VrOn()) {
        if (pp->PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE) {
            LOG_I("VR: monitor vsync off (interval 0x%X -> immediate); the headset sets the pace", pp->PresentationInterval);
            pp->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
        }
        unsigned vw = 0, vh = 0;
        if (lhobvr::game_settings::VrPictureSize(vw, vh)) {
            if (!pp->Windowed) LOG_I("VR: device switched to a window (headset picture %ux%u is not a monitor size)", vw, vh);
            if (!pp->Windowed) g_madeWindowed = true;
            pp->Windowed = TRUE;
            pp->FullScreen_RefreshRateInHz = 0;
            // BUG-008: the game asks for another size when its window changes or
            // when it quits; changing size under the shared eye pictures made it
            // crash. In VR the picture stays the headset's size (a same-size
            // Reset is then skipped on the D3D9Ex device).
            if (pp->BackBufferWidth != vw || pp->BackBufferHeight != vh) {
                LOG_I("VR: the game asked for %ux%u - keeping the headset size %ux%u", pp->BackBufferWidth,
                      pp->BackBufferHeight, vw, vh);
                pp->BackBufferWidth = vw;
                pp->BackBufferHeight = vh;
            }
            return;
        }
        if (cfg->GetBool("render.force_windowed") && !pp->Windowed) {
            g_madeWindowed = true;
            pp->Windowed = TRUE;
            pp->FullScreen_RefreshRateInHz = 0;
            LOG_I("render.force_windowed: device switched to a window");
        }
        return;
    }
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

// vr.d3d9ex (Harry Potter BUG-010): an Ex device's Present can return success
// codes a classic device never does - S_PRESENT_OCCLUDED (window covered, e.g.
// by the SteamVR dashboard) and S_PRESENT_MODE_CHANGED. A 2012 game may take
// anything but D3D_OK as "device lost", so it sees D3D_OK, as it would have.
HRESULT ShieldPresentResult(HRESULT hr) {
    if (!g_deviceIsEx || hr == D3D_OK) return hr;
    static LONG seen = 0;
    const LONG n = InterlockedIncrement(&seen);
    const bool shield = hr == S_PRESENT_OCCLUDED || hr == S_PRESENT_MODE_CHANGED;
    if (n <= 20 || n % 1000 == 0)
        LOG_W("Present returned 0x%08lX (%s, %ld so far)%s", hr,
              hr == S_PRESENT_OCCLUDED ? "window covered" : hr == S_PRESENT_MODE_CHANGED ? "display mode changed" : "other",
              n, shield ? " - game told D3D_OK" : "");
    return shield ? D3D_OK : hr;
}

using TestCoop_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*);
TestCoop_t g_realTestCoop = nullptr;
HRESULT STDMETHODCALLTYPE HookTestCoop(IDirect3DDevice9* dev) { return ShieldPresentResult(g_realTestCoop(dev)); }

HRESULT STDMETHODCALLTYPE HookPresent(IDirect3DDevice9* dev, const RECT* src, const RECT* dst, HWND wnd,
                                      const RGNDATA* dirty) {
    LARGE_INTEGER modStart, modEnd, qpf;
    QueryPerformanceCounter(&modStart);
    lhobvr::slow_frame::OnPresent();  // diagnostics.slow_frame_sampler (BUG-015)
    lhobvr::gpu_time::OnPresent(dev);  // diagnostics.gpu_spikes (BUG-015): the game's own work ends here
    lhobvr::hud_panel::OnPresentStart();  // the game's HUD drawing is over for this frame
    lhobvr::frame_stats::BeforePresent(dev);
    lhobvr::ex_pools::OnPresent();  // textures filled since the last frame (render.texture_staging)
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
    lhobvr::vignette::OnPresent(dev);    // comfort vignette, before the shot and the eye copy (Harry Potter)
    lhobvr::load_cap::OnPresent();       // perf.no_loading_cap, live
    lhobvr::osd::OnPresent(dev);         // view-window readout (Harry Potter)
    lhobvr::motion_bars::OnPresent(dev); // table.motion_bars (BUG-015 test)
    lhobvr::vr_options::OnPresent(dev);  // VR Options rows while open (hold View)
    if (cfg->GetBool("dev.burst_capture")) lhobvr::frame_grab::Burst(dev);
    lhobvr::frame_grab::OnPresent(dev);  // before the marker: a clean picture of the game
    lhobvr::xr_bridge::OnPresent(dev);   // this frame's picture -> the headset (before the marker)
    lhobvr::second_eye::OnPresent(lhobvr::tabletop::FramePairInOne());
    lhobvr::hud_panel::OnPresent();      // hand the HUD picture of a published pair to the headset program
    if (cfg->GetBool("features.stage0_marker")) DrawMarker(dev);
    lhobvr::frame_grab::OnPresent(dev, true);
    lhobvr::xinput_hook::OnPresent();
    lhobvr::camera_hook::OnPresent();
    WatchFront();
    lhobvr::tabletop::OnPresent();       // after the bridge: the camera for the next frame's eye (Harry Potter's views)
    lhobvr::reflections::OnPresent();
    lhobvr::player_marker::OnPresent();
    lhobvr::target_ring::OnPresent();
    lhobvr::cutscene_ff::OnPresent();  // hold to fast-forward (Harry Potter); sets the speed for the clock below
    lhobvr::time_scale::OnPresent();
    lhobvr::audio_clock::LogStats();
    {   // the eye a frame is drawn for is set here, on the Present thread; the
        // cameras must be built on the same thread (render thread off), or a
        // picture could belong to the other eye
        static DWORD s_warned = 0;
        const DWORD camThread = lhobvr::camera_hook::CameraThread();
        if (lhobvr::tabletop::Active() && camThread && camThread != GetCurrentThreadId() &&
            GetTickCount() - s_warned > 10000) {
            s_warned = GetTickCount();
            LOG_W("ASSERT: cameras are built on thread %lu but pictures are presented on thread %lu - the eyes may be "
                  "mixed up (is the game's drawing thread on? render.render_thread)", camThread, GetCurrentThreadId());
        }
    }

    if (!g_smokeLogged && GetTickCount() - g_firstFrameTick > 10000) {
        g_smokeLogged = true;
        LOG_I("SMOKE: proxy=ok mode=ACTIVE device_hooked=%u frames=%u markers=%u flags=loaded d3d9ex=%s "
              "xr_bridge=%s eye_cameras/frame=%u camera_thread=%s controllers=n/a(stage3)",
              g_deviceHooked.load(), frame, g_markers.load(), g_deviceIsEx ? "yes" : "no",
              lhobvr::xr_bridge::StatusText(), lhobvr::camera_hook::EyeCamerasLastFrame(),
              lhobvr::camera_hook::CameraThread() == 0 ? "none-yet"
              : lhobvr::camera_hook::CameraThread() == GetCurrentThreadId() ? "same-as-present" : "OTHER");
    }
    QueryPerformanceCounter(&modEnd);
    QueryPerformanceFrequency(&qpf);
    lhobvr::frame_stats::AddModMs((modEnd.QuadPart - modStart.QuadPart) * 1000.0 / qpf.QuadPart);
    lhobvr::hitch_probe::OnPresent((modEnd.QuadPart - modStart.QuadPart) * 1000.0 / qpf.QuadPart);
    LARGE_INTEGER p0, p1, p2;
    QueryPerformanceCounter(&p0);
    // vr.skip_monitor_present (BUG-015): while the headset paces the game and
    // the game window is hidden, nobody sees the monitor picture, and handing it
    // to Windows sometimes held the game for 10-35 ms (the slow-frame sampler
    // found the slow frames inside this call) - a missed headset frame each time
    const bool skip = cfg->GetBool("vr.skip_monitor_present") && !cfg->GetBool("vr.show_game_window") &&
                      lhobvr::xr_bridge::HostConnected();
    const HRESULT hr = skip ? D3D_OK : g_realPresent(dev, src, dst, wnd, dirty);
    QueryPerformanceCounter(&p1);
    {   // 10 s count of slow monitor presents (diagnostics)
        static unsigned s_n = 0, s_slow = 0, s_skipped = 0;
        static double s_max = 0;
        static DWORD s_t = GetTickCount();
        const double ms = (p1.QuadPart - p0.QuadPart) * 1000.0 / qpf.QuadPart;
        ++s_n;
        if (skip) ++s_skipped;
        if (ms > 8.0) ++s_slow;
        if (ms > s_max) s_max = ms;
        if (GetTickCount() - s_t >= 10000) {
            LOG_I("present: last 10 s %u frames, %u skipped (vr.skip_monitor_present), %u took over 8 ms, longest %.1f ms",
                  s_n, s_skipped, s_slow, s_max);
            s_n = s_slow = s_skipped = 0;
            s_max = 0;
            s_t = GetTickCount();
        }
    }
    {   // vr.headset_clock: game time follows the headset's display times
        const lhobvr::xr_bridge::EyeTarget nx = lhobvr::xr_bridge::NextEye();
        const bool on = (cfg->GetBool("vr.headset_clock") || nx.pairClock) && nx.valid;
        lhobvr::time_scale::SetNextDisplay(on ? nx.displayNs : 0, on ? nx.minNextNs : 0);
    }
    {   // diagnostics.motion_trace (BUG-015): one row per picture while the character moves
        static FILE* s_f = nullptr;
        static unsigned s_rows = 0;
        static lhobvr::xr_bridge::EyeTarget s_cur;  // what this picture was drawn for
        static float s_lastChr[3] = {};
        float cam[16], chr[3];
        if (cfg->GetBool("diagnostics.motion_trace") && s_rows < 60000 && lhobvr::camera_hook::MainCameraWorld(cam) &&
            lhobvr::camera_hook::CharacterPos(chr)) {
            const float dx = chr[0] - s_lastChr[0], dz = chr[2] - s_lastChr[2];
            memcpy(s_lastChr, chr, sizeof(chr));
            if (dx * dx + dz * dz > 1e-8f) {
                if (!s_f) {
                    wchar_t path[MAX_PATH];
                    GetModuleFileNameW(nullptr, path, MAX_PATH);
                    wchar_t* slash = wcsrchr(path, L'\\');
                    if (slash) *slash = 0;
                    SYSTEMTIME st;
                    GetLocalTime(&st);
                    wchar_t name[64];
                    swprintf(name, 64, L"\\lhobvr-logs\\motion-%02d%02d%02d.csv", st.wHour, st.wMinute, st.wSecond);
                    wcscat_s(path, name);
                    if (_wfopen_s(&s_f, path, L"w") != 0) s_f = nullptr;
                    if (s_f) {
                        fprintf(s_f, "real_ms,eye,stereo,second,display_ms,game_ms,cam_x,cam_y,cam_z,chr_x,chr_y,chr_z,by_display,disp_step_ms,step_ms,clamped,ahead_ms,applied,clock_disp_ms,clock_last_disp_ms,cam_yaw,view_x,view_y,view_z,view_yaw,head_yaw\n");
                        LOG_I("motion_trace: writing one row per picture while the character moves (diagnostics.motion_trace)");
                    }
                }
                if (s_f) {
                    int64_t f = 1;
                    const int64_t g = lhobvr::time_scale::GameFrameStart(&f);
                    const lhobvr::time_scale::StepInfo si = lhobvr::time_scale::LastStep();  // the step that started this frame
                    // the eye camera built for the next frame, and the headset's own heading
                    float v[16];
                    lhobvr::tabletop::LastView(v);
                    const lhobvr::xr_bridge::EyeTarget nx = lhobvr::xr_bridge::NextEye();
                    const float qx = nx.quat[0], qy = nx.quat[1], qz = nx.quat[2], qw = nx.quat[3];
                    const float hfx = -2.0f * (qx * qz + qw * qy), hfz = -(1.0f - 2.0f * (qx * qx + qy * qy));
                    static const int64_t s_from = p1.QuadPart;  // whole numbers: see FakeTick in xr_bridge.cpp
                    const int64_t us = (p1.QuadPart - s_from) * 1000000 / qpf.QuadPart;
                    const uint64_t dus = s_cur.displayNs / 1000;
                    fprintf(s_f, "%lld.%03lld,%d,%d,%d,%llu.%03llu,%.3f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%d,%.3f,%.3f,%d,%.3f,%.3f,%.3f,%.3f,%.6f,%.5f,%.5f,%.5f,%.6f,%.6f\n",
                            us / 1000, us % 1000, s_cur.eye, s_cur.stereo ? 1 : 0, s_cur.second ? 1 : 0,
                            dus / 1000, dus % 1000, f ? g * 1000.0 / f : 0.0, cam[12], cam[13], cam[14], chr[0], chr[1], chr[2],
                            si.byDisplay ? 1 : 0, si.dispStepMs, si.stepMs, si.clamped ? 1 : 0, si.aheadMs, si.applied,
                            si.dispNs / 1e6, si.lastDispNs / 1e6, std::atan2(cam[8], cam[10]), v[12], v[13], v[14],
                            std::atan2(v[8], v[10]), std::atan2(hfx, hfz));
                    if (++s_rows % 1440 == 0) fflush(s_f);
                }
            }
        }
        s_cur = lhobvr::xr_bridge::NextEye();
    }
    lhobvr::time_scale::FrameBoundary(cfg->GetBool("vr.even_frame_clock") && lhobvr::xr_bridge::HeadsetPaced());
    QueryPerformanceCounter(&p2);
    lhobvr::hitch_probe::NotePresent((p1.QuadPart - p0.QuadPart) * 1000.0 / qpf.QuadPart,
                                     (p2.QuadPart - p1.QuadPart) * 1000.0 / qpf.QuadPart);
    lhobvr::frame_stats::AfterPresent(dev);
    return ShieldPresentResult(hr);
}

HRESULT STDMETHODCALLTYPE HookReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    ++g_resets;
    LogPresentParams("Reset", pp);
    lhobvr::frame_stats::OnDeviceLost();
    ApplyOverrides(pp);
    if (g_deviceIsEx && pp && g_havePP && pp->BackBufferWidth == g_pp.BackBufferWidth &&
        pp->BackBufferHeight == g_pp.BackBufferHeight && pp->Windowed == g_pp.Windowed &&
        pp->BackBufferFormat == g_pp.BackBufferFormat && pp->BackBufferCount == g_pp.BackBufferCount &&
        pp->MultiSampleType == g_pp.MultiSampleType) {
        // vr.d3d9ex: an Ex device is never lost, and nothing changes - a real
        // Reset would only fail because of the managed-texture stand-ins
        LOG_I("Reset skipped (D3D9Ex device, same mode)");
        return D3D_OK;
    }
    lhobvr::xr_bridge::OnPreReset();
    const HRESULT hr = g_realReset(dev, pp);
    LOG_I("Reset -> 0x%08lX%s", hr, (FAILED(hr) && g_deviceIsEx) ? " (D3D9Ex: a mode change needs every DEFAULT resource released)" : "");
    if (SUCCEEDED(hr) && pp) g_pp = *pp, g_havePP = true;
    if (SUCCEEDED(hr) && pp) ShowGameWindow(pp->hDeviceWindow ? pp->hDeviceWindow : g_gameWnd, pp);
    return hr;
}

// The game only accepts a picture size from the adapter's mode list. In VR the
// headset's size is added to that list (as the last mode of every format and
// refresh rate), so the game takes it from pcconfig.txt like any screen size;
// and it caps its size at the desktop's, so the "desktop" is reported at least
// that big (it runs in a window anyway).
using GetModeCount_t = UINT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DFORMAT);
using EnumModes_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DFORMAT, UINT, D3DDISPLAYMODE*);
using GetDisplayMode_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDISPLAYMODE*);
GetModeCount_t g_realGetModeCount = nullptr;
EnumModes_t g_realEnumModes = nullptr;
GetDisplayMode_t g_realGetDisplayMode = nullptr;

bool ExtraMode(unsigned& w, unsigned& h) { return VrOn() && lhobvr::game_settings::VrPictureSize(w, h); }

UINT ExtraRates(IDirect3D9* d3d, UINT adapter, D3DFORMAT fmt, UINT n, UINT* rates, UINT maxRates) {
    UINT count = 0;
    for (UINT i = 0; i < n; ++i) {
        D3DDISPLAYMODE m{};
        if (FAILED(g_realEnumModes(d3d, adapter, fmt, i, &m))) continue;
        bool seen = false;
        for (UINT k = 0; k < count; ++k) seen |= rates[k] == m.RefreshRate;
        if (!seen && count < maxRates) rates[count++] = m.RefreshRate;
    }
    return count;
}

UINT STDMETHODCALLTYPE HookGetModeCount(IDirect3D9* d3d, UINT adapter, D3DFORMAT fmt) {
    const UINT n = g_realGetModeCount(d3d, adapter, fmt);
    unsigned w = 0, h = 0;
    UINT rates[16];
    const UINT extra = n && ExtraMode(w, h) ? ExtraRates(d3d, adapter, fmt, n, rates, 16) : 0;
    static int logged = 0;
    if (extra && logged < 2) {
        ++logged;
        LOG_I("GetAdapterModeCount(adapter %u, format %d) = %u + %u headset-size modes", adapter, fmt, n, extra);
    }
    return n + extra;
}

HRESULT STDMETHODCALLTYPE HookEnumModes(IDirect3D9* d3d, UINT adapter, D3DFORMAT fmt, UINT index, D3DDISPLAYMODE* mode) {
    unsigned w = 0, h = 0;
    const UINT n = g_realGetModeCount(d3d, adapter, fmt);
    if (n && index >= n && mode && ExtraMode(w, h)) {
        UINT rates[16];
        const UINT extra = ExtraRates(d3d, adapter, fmt, n, rates, 16);
        if (index - n >= extra) return D3DERR_INVALIDCALL;
        mode->Width = w, mode->Height = h, mode->RefreshRate = rates[index - n], mode->Format = fmt;
        return D3D_OK;
    }
    return g_realEnumModes(d3d, adapter, fmt, index, mode);
}

HRESULT STDMETHODCALLTYPE HookGetDisplayMode(IDirect3D9* d3d, UINT adapter, D3DDISPLAYMODE* mode) {
    const HRESULT hr = g_realGetDisplayMode(d3d, adapter, mode);
    unsigned w = 0, h = 0;
    if (SUCCEEDED(hr) && mode && adapter == 0 && ExtraMode(w, h) && (mode->Width < w || mode->Height < h)) {
        static bool logged = false;
        if (!logged) {
            logged = true;
            LOG_I("GetAdapterDisplayMode: desktop %ux%u reported as %ux%u (headset size)", mode->Width, mode->Height, w, h);
        }
        mode->Width = w, mode->Height = h;
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE HookCreateDevice(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND focus,
                                           DWORD flags, D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** out) {
    LogPresentParams("CreateDevice", pp);
    ApplyOverrides(pp);
    LOG_I("CreateDevice: adapter=%u type=%d flags=0x%08lX%s", adapter, type, flags,
          (flags & D3DCREATE_PUREDEVICE) ? " (PURE device)" : "");
    HRESULT hr = E_FAIL;
    bool ex = false;
    static bool inEx = false;  // CreateDeviceEx might come back through CreateDevice
    if (g_d3dIsEx && pp && out && !inEx) {
        // vr.d3d9ex: the same device, created as D3D9Ex so eye pictures can be shared on the graphics card
        D3DDISPLAYMODEEX mode{sizeof(mode), pp->BackBufferWidth, pp->BackBufferHeight, pp->FullScreen_RefreshRateInHz,
                              pp->BackBufferFormat, D3DSCANLINEORDERING_PROGRESSIVE};
        IDirect3DDevice9Ex* devEx = nullptr;
        inEx = true;
        hr = static_cast<IDirect3D9Ex*>(d3d)->CreateDeviceEx(adapter, type, focus, flags, pp, pp->Windowed ? nullptr : &mode, &devEx);
        inEx = false;
        LOG_I("CreateDeviceEx -> 0x%08lX device=%p", hr, SUCCEEDED(hr) ? devEx : nullptr);
        if (SUCCEEDED(hr)) *out = devEx, ex = true;
    }
    if (!ex) {
        hr = g_realCreateDevice(d3d, adapter, type, focus, flags, pp, out);
        LOG_I("CreateDevice -> 0x%08lX device=%p", hr, (SUCCEEDED(hr) && out) ? *out : nullptr);
    }
    if (ex && !lhobvr::ex_pools::Install(*out)) {
        // without stand-ins the game's managed textures would fail: use a classic device
        (*out)->Release();
        *out = nullptr;
        ex = false;
        LOG_E("vr.d3d9ex: falling back to a classic D3D9 device");
        hr = g_realCreateDevice(d3d, adapter, type, focus, flags, pp, out);
    }
    g_deviceIsEx = ex;
    if (SUCCEEDED(hr) && pp) g_pp = *pp, g_havePP = true;
    if (SUCCEEDED(hr) && out && *out && !g_realPresent) {
        bool ok = Hook(VtableSlot(*out, kDevice_Present), reinterpret_cast<void*>(&HookPresent),
                       reinterpret_cast<void**>(&g_realPresent), "IDirect3DDevice9::Present");
        ok &= Hook(VtableSlot(*out, kDevice_SetViewport), reinterpret_cast<void*>(&HookSetViewport),
                   reinterpret_cast<void**>(&g_realSetViewport), "IDirect3DDevice9::SetViewport");
        ok &= Hook(VtableSlot(*out, kDevice_Reset), reinterpret_cast<void*>(&HookReset),
                   reinterpret_cast<void**>(&g_realReset), "IDirect3DDevice9::Reset");
        if (g_deviceIsEx)
            Hook(VtableSlot(*out, kDevice_TestCooperativeLevel), reinterpret_cast<void*>(&HookTestCoop),
                 reinterpret_cast<void**>(&g_realTestCoop), "IDirect3DDevice9::TestCooperativeLevel");
        g_deviceHooked = ok ? 1 : 0;
        lhobvr::xinput_hook::Install();
        if (VrOn()) lhobvr::hud_panel::Install(*out, g_deviceIsEx, false);  // Harry Potter's HUD panel (hud.panel)
        if (lhobvr::camera_hook::Install() && lhobvr::entry::KnownBuild()) lhobvr::ribbons::Install();  // render.chain_follows_eye (BUG-035)
        lhobvr::vr_options::Install();  // "VR Options" line in the pause menu (ui.vr_options)
        lhobvr::time_scale::Install();
        lhobvr::audio_clock::Install();  // cutscene.smooth_audio_clock (BUG-015)
        lhobvr::sleep_watch::Install();
        lhobvr::load_cap::Install();
        lhobvr::hitch_probe::Install(*out, true);  // stutter probe (diagnostics.hitch_probe); hud_panel keeps CreateVertexShader     // the game's 60 fps cap (perf.no_loading_cap)  // who makes the drawing thread sleep (Harry Potter)
        if (VrOn()) lhobvr::xr_bridge::OnDeviceCreated(*out);  // only in the game, not the test programs
        ShowGameWindow(pp && pp->hDeviceWindow ? pp->hDeviceWindow : focus, pp);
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
    IDirect3D9* d3d = nullptr;
    const auto cfg = lhobvr::live_config::Get();
    if (lhobvr::entry::GetMode() == lhobvr::entry::Mode::Active && VrOn() && cfg->GetBool("vr.d3d9ex")) {
        // vr.d3d9ex: an Ex object, so CreateDevice can make a D3D9Ex device
        using CreateEx_t = HRESULT(WINAPI*)(UINT, IDirect3D9Ex**);
        const auto createEx = reinterpret_cast<CreateEx_t>(lhobvr::SystemD3D9Proc("Direct3DCreate9Ex"));
        IDirect3D9Ex* d3dEx = nullptr;
        if (createEx && SUCCEEDED(createEx(sdkVersion, &d3dEx)) && d3dEx) d3d = d3dEx, g_d3dIsEx = true;
        else LOG_W("vr.d3d9ex: Direct3DCreate9Ex unavailable - classic D3D9");
    }
    if (!d3d) d3d = real(sdkVersion);
    LOG_I("Direct3DCreate9(sdk=%u) -> %p%s", sdkVersion, d3d, g_d3dIsEx ? " (D3D9Ex object)" : "");
    if (d3d && lhobvr::entry::GetMode() == lhobvr::entry::Mode::Active && !g_realCreateDevice) {
        Hook(VtableSlot(d3d, kD3D9_CreateDevice), reinterpret_cast<void*>(&HookCreateDevice),
             reinterpret_cast<void**>(&g_realCreateDevice), "IDirect3D9::CreateDevice");
        Hook(VtableSlot(d3d, kD3D9_GetAdapterModeCount), reinterpret_cast<void*>(&HookGetModeCount),
             reinterpret_cast<void**>(&g_realGetModeCount), "IDirect3D9::GetAdapterModeCount");
        Hook(VtableSlot(d3d, kD3D9_EnumAdapterModes), reinterpret_cast<void*>(&HookEnumModes),
             reinterpret_cast<void**>(&g_realEnumModes), "IDirect3D9::EnumAdapterModes");
        Hook(VtableSlot(d3d, kD3D9_GetAdapterDisplayMode), reinterpret_cast<void*>(&HookGetDisplayMode),
             reinterpret_cast<void**>(&g_realGetDisplayMode), "IDirect3D9::GetAdapterDisplayMode");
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
bool BackBuffer(unsigned& w, unsigned& h) {
    w = g_bbW, h = g_bbH;
    return w != 0 && h != 0;
}
}  // namespace lhobvr::viewports
