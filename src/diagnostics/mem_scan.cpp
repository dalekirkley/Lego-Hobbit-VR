#include "diagnostics/mem_scan.h"

#include <windows.h>
#include <d3d9.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/entry.h"
#include "core/project.h"
#include "diagnostics/log.h"
#include "render/camera_hook.h"
#include "render/viewports.h"

namespace lhobvr::mem_scan {
namespace {

std::vector<uintptr_t> g_hits;
uintptr_t g_markRva = 0;
unsigned g_markFrames = 0;
uintptr_t g_base = 0;

bool FindDataSection(uintptr_t& start, size_t& size) {
    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(g_base + dos->e_lfanew);
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++s) {
        if (memcmp(s->Name, ".data", 6) == 0) {
            start = g_base + s->VirtualAddress;
            size = s->Misc.VirtualSize;
            return true;
        }
    }
    return false;
}

bool ReadTrigger(const wchar_t* name, std::string& text) {
    const std::wstring path = entry::ModDir() + L"\\" + name;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    char buf[256] = {};
    DWORD n = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &n, nullptr);
    CloseHandle(h);
    DeleteFileW(path.c_str());
    text.assign(buf, n);
    return true;
}

void Scan(const std::string& args) {
    float x = 0, y = 0, z = 0, r = 2.0f;
    if (sscanf_s(args.c_str(), "%f %f %f %f", &x, &y, &z, &r) < 3) {
        float t[16];
        if (!camera_hook::TargetWorld(t)) {
            LOG_W("memscan: no point given and no camera target seen yet");
            return;
        }
        x = t[12], y = t[13], z = t[14];
    }
    uintptr_t start = 0;
    size_t size = 0;
    if (!FindDataSection(start, size)) {
        LOG_W("memscan: .data section not found");
        return;
    }
    g_hits.clear();
    const float r2 = r * r;
    for (size_t off = 0; off + 12 <= size; off += 4) {
        const float* f = reinterpret_cast<const float*>(start + off);
        const float dx = f[0] - x, dy = f[1] - y, dz = f[2] - z;
        if (dx * dx + dy * dy + dz * dz <= r2 && std::isfinite(f[0])) g_hits.push_back(start + off);
        if (g_hits.size() >= 200) break;
    }
    LOG_I("memscan: %zu places in .data within %.2f of (%.3f %.3f %.3f)", g_hits.size(), r, x, y, z);
    for (uintptr_t a : g_hits) {
        const float* f = reinterpret_cast<const float*>(a);
        LOG_I("memscan  exe+0x%07X = (%.3f %.3f %.3f)", static_cast<unsigned>(a - g_base), f[0], f[1], f[2]);
    }
}

void Watch() {
    LOG_I("memwatch: %zu places", g_hits.size());
    for (uintptr_t a : g_hits) {
        const float* f = reinterpret_cast<const float*>(a);
        LOG_I("memwatch exe+0x%07X = (%.3f %.3f %.3f)", static_cast<unsigned>(a - g_base), f[0], f[1], f[2]);
    }
}

}  // namespace

void OnPresent() {
    static unsigned tick = 0;
    if (++tick % 30 != 0) return;
    std::string args;
    if (ReadTrigger(L"lhobvr_memscan", args)) Scan(args);
    if (ReadTrigger(L"lhobvr_memwatch", args)) Watch();
    if (ReadTrigger(L"lhobvr_markaddr", args)) {
        unsigned rva = 0;
        sscanf_s(args.c_str(), "%x", &rva);
        uintptr_t start = 0;
        size_t size = 0;
        if (!g_base) FindDataSection(start, size);  // sets g_base
        g_markRva = rva;
        g_markFrames = 0;
        LOG_I("markaddr: %s", rva ? "drawing" : "off");
    }
}

void DrawPointMarker(IDirect3DDevice9* dev) {
    if (!g_markRva) return;
    float cam[16], fovV = 0, hw = 0;
    if (!camera_hook::MainCameraWorld(cam) || !camera_hook::MainCameraLens(fovV, hw)) return;
    const float* p = reinterpret_cast<const float*>(g_base + g_markRva);
    float x = 0, y = 0;
    const bool front = project::ToPicture(cam, fovV, hw, p, x, y);
    IDirect3DSurface9* bb = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    D3DSURFACE_DESC d{};
    bb->GetDesc(&d);
    // -1..1 spans the game's picture area (a letterboxed strip, not the screen).
    unsigned vx = 0, vy = 0, vw = d.Width, vh = d.Height;
    viewports::Picture(vx, vy, vw, vh);
    const float px = vx + (x + 1.0f) * 0.5f * vw, py = vy + (1.0f - y) * 0.5f * vh;
    const LONG s = static_cast<LONG>(d.Height / 60) + 2;
    if (front && px > s && py > s && px < d.Width - s && py < d.Height - s) {
        const RECT r{static_cast<LONG>(px) - s, static_cast<LONG>(py) - s, static_cast<LONG>(px) + s,
                     static_cast<LONG>(py) + s};
        dev->ColorFill(bb, &r, D3DCOLOR_XRGB(255, 0, 255));
    }
    bb->Release();
    if (++g_markFrames % 300 == 1)
        LOG_I("markaddr exe+0x%X: point (%.2f %.2f %.2f) -> picture (%.3f %.3f)%s, lens fov %.3f h/w %.4f",
              static_cast<unsigned>(g_markRva), p[0], p[1], p[2], x, y, front ? "" : " behind camera", fovV, hw);
}

}  // namespace lhobvr::mem_scan
