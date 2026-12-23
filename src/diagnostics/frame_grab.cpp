#include "diagnostics/frame_grab.h"

#include <windows.h>
#include <d3d9.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/entry.h"
#include "core/time_scale.h"
#include "diagnostics/log.h"
#include "render/camera_hook.h"

namespace lhobvr::frame_grab {

bool WriteBmp(const wchar_t* path, const void* pixels, int width, int height, int pitch) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"wb") != 0 || !f) return false;
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    const DWORD imageBytes = static_cast<DWORD>(width) * height * 4;
    fh.bfType = 0x4D42;  // "BM"
    fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + imageBytes;
    ih.biSize = sizeof(ih);
    ih.biWidth = width;
    ih.biHeight = -height;  // top-down rows
    ih.biPlanes = 1;
    ih.biBitCount = 32;
    ih.biCompression = BI_RGB;
    ih.biSizeImage = imageBytes;
    bool ok = fwrite(&fh, sizeof(fh), 1, f) == 1 && fwrite(&ih, sizeof(ih), 1, f) == 1;
    const auto* row = static_cast<const unsigned char*>(pixels);
    for (int y = 0; ok && y < height; ++y, row += pitch) {
        // X8R8G8B8 has an undefined top byte: force opaque so viewers show it.
        static thread_local std::basic_string<unsigned char> line;
        line.assign(row, row + static_cast<size_t>(width) * 4);
        for (int x = 0; x < width; ++x) line[static_cast<size_t>(x) * 4 + 3] = 0xFF;
        ok = fwrite(line.data(), 1, line.size(), f) == line.size();
    }
    fclose(f);
    return ok;
}

namespace {

bool Grab(IDirect3DDevice9* device, const std::wstring& out) {
    IDirect3DSurface9* back = nullptr;
    if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back))) return false;
    D3DSURFACE_DESC d{};
    back->GetDesc(&d);
    bool ok = false;
    IDirect3DSurface9* sys = nullptr;
    if (d.MultiSampleType == D3DMULTISAMPLE_NONE &&
        (d.Format == D3DFMT_X8R8G8B8 || d.Format == D3DFMT_A8R8G8B8) &&
        SUCCEEDED(device->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
        SUCCEEDED(device->GetRenderTargetData(back, sys))) {
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(sys->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            ok = WriteBmp(out.c_str(), lr.pBits, static_cast<int>(d.Width), static_cast<int>(d.Height), lr.Pitch);
            sys->UnlockRect();
        }
    }
    if (sys) sys->Release();
    back->Release();
    LOG_I("frame_grab: %ux%u fmt=%u msaa=%u -> %s", d.Width, d.Height, static_cast<unsigned>(d.Format),
          static_cast<unsigned>(d.MultiSampleType), ok ? "lhobvr_shot.bmp" : "FAILED");
    return ok;
}

std::atomic<int> g_snapNo{0};
std::atomic<bool> g_snapWanted{false};
int g_snapEye = 0, g_snapNoNow = 0;
int g_snapStamp = 0;  // HHMMSS of the snapshot (names never repeat across sessions)

}  // namespace

int Snapshot() {
    g_snapWanted = true;
    return g_snapNo.load() + 1;
}

void OnPresent(IDirect3DDevice9* device, bool marked) {
    if (!marked && g_snapWanted.exchange(false)) {
        g_snapNoNow = ++g_snapNo;
        SYSTEMTIME st;
        GetLocalTime(&st);
        g_snapStamp = st.wHour * 10000 + st.wMinute * 100 + st.wSecond;
        g_snapEye = 2;
    }
    if (!marked && g_snapEye > 0) {  // this picture and the next = both eyes
        wchar_t name[64];
        swprintf_s(name, L"\\lhobvr-logs\\snap-%06d-%02d-eye%d.bmp", g_snapStamp, g_snapNoNow, 3 - g_snapEye);
        const bool ok = Grab(device, entry::ModDir() + name);
        LOG_I("SNAPSHOT %02d: %ls %s", g_snapNoNow, name + 1, ok ? "saved" : "FAILED");
        --g_snapEye;
        return;
    }
    static DWORD lastPolls[2] = {};
    DWORD& lastPoll = lastPolls[marked];
    const DWORD now = GetTickCount();
    if (now - lastPoll < 250) return;
    lastPoll = now;
    const std::wstring trigger = entry::ModDir() + (marked ? L"\\lhobvr_shot_marked" : L"\\lhobvr_shot");
    if (GetFileAttributesW(trigger.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    char what[8] = {};
    FILE* f = nullptr;
    if (_wfopen_s(&f, trigger.c_str(), L"rb") == 0 && f) {
        fread(what, 1, sizeof(what) - 1, f);
        fclose(f);
    }
    DeleteFileW(trigger.c_str());
    if (!marked && strncmp(what, "snap", 4) == 0) {  // the player's snapshot button, for tests
        LOG_I("SNAPSHOT %02d taken by a test file", Snapshot());
        camera_hook::DumpNextFrame();
        return;
    }
    Grab(device, entry::ModDir() + L"\\lhobvr_shot.bmp");
}

namespace {

constexpr int kBurstFrames = 240;
constexpr int kHalvings = 3;

struct BurstMeta {  // one per picture, written before its grey pixels
    double realMs, gameMs;
    float cam[16], chr[3], pad;
};

struct BurstState {
    std::vector<IDirect3DSurface9*> rts;
    IDirect3DSurface9* sys = nullptr;
    std::vector<unsigned char> data;
    int w = 0, h = 0, n = -1;  // -1 = not recording
    void Free() {
        for (auto* s : rts) s->Release();
        rts.clear();
        if (sys) sys->Release();
        sys = nullptr;
    }
} g_burst;

// Halving with a linear filter is an exact 2x2 average, so nothing shimmers.
bool BurstFrame(IDirect3DDevice9* device) {
    BurstState& b = g_burst;
    IDirect3DSurface9* back = nullptr;
    if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back))) return false;
    D3DSURFACE_DESC d{};
    back->GetDesc(&d);
    bool ok = true;
    if (b.rts.empty()) {
        for (int i = 1; ok && i <= kHalvings; ++i) {
            IDirect3DSurface9* s = nullptr;
            ok = SUCCEEDED(device->CreateRenderTarget(d.Width >> i, d.Height >> i, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE,
                                                      0, FALSE, &s, nullptr));
            if (ok) b.rts.push_back(s);
        }
        b.w = d.Width >> kHalvings;
        b.h = d.Height >> kHalvings;
        ok = ok && SUCCEEDED(device->CreateOffscreenPlainSurface(b.w, b.h, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &b.sys, nullptr));
        if (ok) b.data.reserve(kBurstFrames * (sizeof(BurstMeta) + static_cast<size_t>(b.w) * b.h));
    }
    IDirect3DSurface9* from = back;
    for (size_t i = 0; ok && i < b.rts.size(); ++i) {
        const LONG w = static_cast<LONG>(d.Width >> (i + 1)), h = static_cast<LONG>(d.Height >> (i + 1));
        const RECT src{0, 0, w * 2, h * 2};
        ok = SUCCEEDED(device->StretchRect(from, &src, b.rts[i], nullptr, D3DTEXF_LINEAR));
        from = b.rts[i];
    }
    back->Release();
    D3DLOCKED_RECT lr{};
    if (!ok || FAILED(device->GetRenderTargetData(b.rts.back(), b.sys)) || FAILED(b.sys->LockRect(&lr, nullptr, D3DLOCK_READONLY)))
        return false;
    BurstMeta m{};
    int64_t f = 1;
    LARGE_INTEGER qf;
    QueryPerformanceFrequency(&qf);
    const int64_t g = time_scale::GameFrameStart(&f);
    m.realMs = time_scale::RealQpc() * 1000.0 / qf.QuadPart;
    m.gameMs = f ? g * 1000.0 / f : 0.0;
    camera_hook::MainCameraWorld(m.cam);
    camera_hook::CharacterPos(m.chr);
    const auto* mb = reinterpret_cast<const unsigned char*>(&m);
    b.data.insert(b.data.end(), mb, mb + sizeof(m));
    for (int y = 0; y < b.h; ++y) {
        const auto* p = static_cast<const unsigned char*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch;
        for (int x = 0; x < b.w; ++x, p += 4) b.data.push_back(static_cast<unsigned char>((p[0] + 2 * p[1] + p[2]) >> 2));
    }
    b.sys->UnlockRect();
    return true;
}

}  // namespace

void Burst(IDirect3DDevice9* device) {
    BurstState& b = g_burst;
    if (b.n < 0) {
        static DWORD last = 0;
        const DWORD now = GetTickCount();
        if (now - last < 250) return;
        last = now;
        const std::wstring trigger = entry::ModDir() + L"\\lhobvr_burst";
        if (GetFileAttributesW(trigger.c_str()) == INVALID_FILE_ATTRIBUTES) return;
        DeleteFileW(trigger.c_str());
        b.n = 0;
    }
    const bool ok = BurstFrame(device);
    if (ok && ++b.n < kBurstFrames) return;
    FILE* f = nullptr;
    const std::wstring out = entry::ModDir() + L"\\lhobvr_burst.raw";
    if (ok && _wfopen_s(&f, out.c_str(), L"wb") == 0 && f) {
        const int head[4] = {b.w, b.h, b.n, static_cast<int>(sizeof(BurstMeta))};
        fwrite(head, sizeof(head), 1, f);
        fwrite(b.data.data(), 1, b.data.size(), f);
        fclose(f);
    }
    LOG_I("frame_grab: burst %s, %d pictures of %dx%d", ok && f ? "saved" : "FAILED", b.n, b.w, b.h);
    b.Free();
    std::vector<unsigned char>().swap(b.data);
    b.n = -1;
}

}  // namespace lhobvr::frame_grab
