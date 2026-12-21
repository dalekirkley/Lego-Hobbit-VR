// Stand-in "game" for no-headset tests of the d3d9 proxy.
// Loads d3d9.dll the same way the game does (import by name, app folder first),
// creates a windowed device, renders blue frames and reads back the pixel where
// the Stage 0 marker should be.
//
// Usage: d3d9_harness.exe <seconds> [hotreload]
// Prints one line: RESULT active=.. hooked=.. frames=.. markers=.. marker_pixel=.. perf=.. [hot_off_pixel=..]
// Exit code 0 if the run completed (the PowerShell runner judges the values).
#include <windows.h>
#include <d3d9.h>
#include <shlobj.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include "core/status.h"

static bool IsMarkerColor(DWORD px) {
    const int r = (px >> 16) & 255, g = (px >> 8) & 255, b = px & 255;
    // Either blink phase of the square: bright (0,230,60) or dark (0,90,25).
    return r < 30 && g > 60 && b < 100 && g > b;
}

static DWORD ReadPixel(IDirect3DDevice9* dev, int x, int y) {
    IDirect3DSurface9* bb = nullptr;
    DWORD px = 0xDEADBEEF;
    if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) {
        D3DLOCKED_RECT lr{};
        RECT r{x, y, x + 1, y + 1};
        if (SUCCEEDED(bb->LockRect(&lr, &r, D3DLOCK_READONLY))) {
            px = *static_cast<DWORD*>(lr.pBits) & 0x00FFFFFF;
            bb->UnlockRect();
        }
        bb->Release();
    }
    return px;
}

int wmain(int argc, wchar_t** argv) {
    const double seconds = argc > 1 ? _wtof(argv[1]) : 2.0;
    bool hotReload = false, immediate = false;  // "immediate": ask for vsync off, as the game does
    for (int i = 2; i < argc; ++i) {
        if (wcscmp(argv[i], L"hotreload") == 0) hotReload = true;
        if (wcscmp(argv[i], L"immediate") == 0) immediate = true;
    }

    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"lhobvr_harness";
    RegisterClassW(&wc);
    HWND wnd = CreateWindowW(wc.lpszClassName, L"LEGO Hobbit VR harness", WS_OVERLAPPEDWINDOW, 0, 0, 320, 240,
                             nullptr, nullptr, wc.hInstance, nullptr);

    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d) { std::printf("RESULT error=Direct3DCreate9_failed\n"); return 2; }

    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_COPY;  // keeps back buffer contents after Present
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.BackBufferWidth = 320;
    pp.BackBufferHeight = 240;
    pp.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    pp.PresentationInterval = immediate ? D3DPRESENT_INTERVAL_IMMEDIATE : D3DPRESENT_INTERVAL_ONE;
    IDirect3DDevice9* dev = nullptr;
    HRESULT hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, wnd,
                                   D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
    if (FAILED(hr)) { std::printf("RESULT error=CreateDevice_0x%08lX\n", hr); return 2; }

    // A forwarded export the game's d3dx9 also uses: must not crash.
    const int perf = D3DPERF_GetStatus();

    // Like the game: draw inside a letterbox, so the top-left corner is outside
    // the drawing area when the frame is presented.
    const D3DVIEWPORT9 full{0, 0, 320, 240, 0.0f, 1.0f}, letterbox{0, 40, 320, 160, 0.0f, 1.0f};
    bool viewportKept = true;
    auto frame = [&] {
        dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        dev->SetViewport(&full);
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(20, 40, 200), 1.0f, 0);
        dev->BeginScene();
        dev->SetViewport(&letterbox);
        const RECT scissor{0, 40, 320, 200};
        dev->SetScissorRect(&scissor);
        dev->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
        dev->EndScene();
        dev->Present(nullptr, nullptr, nullptr, nullptr);
        D3DVIEWPORT9 now{};
        dev->GetViewport(&now);
        if (memcmp(&now, &letterbox, sizeof now) != 0) viewportKept = false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    };

    const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(seconds * 1000);
    while (GetTickCount64() < end) frame();
    const DWORD markerPixel = ReadPixel(dev, 20, 20);
    const DWORD outsidePixel = ReadPixel(dev, 100, 100);

    DWORD hotOffPixel = 0;
    if (hotReload) {
        // Turn the marker off by editing lhobvr.ini, like a user would.
        { std::ofstream("lhobvr.ini", std::ios::app) << "\nfeatures.stage0_marker = false\n"; }
        const ULONGLONG until = GetTickCount64() + 2000;
        while (GetTickCount64() < until) frame();
        hotOffPixel = ReadPixel(dev, 20, 20);
    }

    LhobVrStatus st{};
    using GetStatus_t = void(__stdcall*)(LhobVrStatus*);
    auto getStatus = reinterpret_cast<GetStatus_t>(GetProcAddress(GetModuleHandleW(L"d3d9.dll"), "LhobVr_GetStatus"));
    if (getStatus) getStatus(&st);

    // the same question the game asks before it opens its settings and saves
    char profile[MAX_PATH] = {};
    SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, profile);

    std::printf("RESULT proxy_loaded=%d active=%u hooked=%u frames=%u markers=%u marker_pixel=%d marker_raw=%06lX outside_pixel=%06lX perf=%d",
                getStatus ? 1 : 0, st.active, st.deviceHooked, st.framesPresented, st.markersDrawn,
                IsMarkerColor(markerPixel) ? 1 : 0, markerPixel, outsidePixel, perf);
    std::printf(" viewport_kept=%d", viewportKept ? 1 : 0);
    std::printf(" interval=%s", pp.PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE ? "immediate"
                                : pp.PresentationInterval == D3DPRESENT_INTERVAL_ONE    ? "one" : "other");
    std::printf(" test_profile=%d", strstr(profile, "lhobvr-test-profile") ? 1 : 0);
    if (hotReload) std::printf(" hot_off_pixel=%d", IsMarkerColor(hotOffPixel) ? 1 : 0);
    std::printf("\n");

    dev->Release();
    d3d->Release();
    DestroyWindow(wnd);
    return 0;
}
