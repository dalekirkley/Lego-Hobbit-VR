#include "diagnostics/frame_grab.h"

#include <windows.h>
#include <d3d9.h>

#include <cstdio>
#include <string>

#include "core/entry.h"
#include "diagnostics/log.h"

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

}  // namespace

void OnPresent(IDirect3DDevice9* device, bool marked) {
    static DWORD lastPolls[2] = {};
    DWORD& lastPoll = lastPolls[marked];
    const DWORD now = GetTickCount();
    if (now - lastPoll < 250) return;
    lastPoll = now;
    const std::wstring trigger = entry::ModDir() + (marked ? L"\\lhobvr_shot_marked" : L"\\lhobvr_shot");
    if (GetFileAttributesW(trigger.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    DeleteFileW(trigger.c_str());
    Grab(device, entry::ModDir() + L"\\lhobvr_shot.bmp");
}

}  // namespace lhobvr::frame_grab
