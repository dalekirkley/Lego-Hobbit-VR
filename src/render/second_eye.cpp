#include "render/second_eye.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>

#include "core/config.h"
#include "core/entry.h"
#include "core/shader_names.h"
#include "diagnostics/log.h"
#include "render/camera_hook.h"
#include "render/shaders/second_eye_colour.h"
#include "render/shaders/second_eye_map.h"
#include "render/shaders/second_eye_tiles.h"
#include "render/shaders/second_eye_window.h"
#include "render/tabletop.h"

namespace lhobvr::second_eye {
namespace {

std::unordered_map<IDirect3DPixelShader9*, int> g_readers;  // pixel shaders that read the depth picture -> sampler
int g_reg = -1;                                              // of the shader set now
int g_logged = 0;

constexpr D3DFORMAT kINTZ = static_cast<D3DFORMAT>(MAKEFOURCC('I', 'N', 'T', 'Z'));
constexpr float kMaxShift = 0.07f;  // of the picture's width: a thing about 40 cm from the eyes

IDirect3DTexture9* g_depth = nullptr;  // the game's (ours to release)
IDirect3DTexture9* g_map = nullptr;    // where each pixel of the other eye's picture comes from
UINT g_mapW = 0, g_mapH = 0;
IDirect3DTexture9 *g_tiles = nullptr, *g_window = nullptr;  // 1/16 by 1/8 of its size: the largest shifts
IDirect3DPixelShader9 *g_psMap = nullptr, *g_psColour = nullptr, *g_psTiles = nullptr, *g_psWindow = nullptr;
UINT TileW(UINT w) { return (w + 15) / 16; }
UINT TileH(UINT h) { return (h + 7) / 8; }

void ReleaseMaps() {
    for (IDirect3DTexture9** t : {&g_map, &g_tiles, &g_window})
        if (*t) (*t)->Release(), *t = nullptr;
}
IDirect3DStateBlock9* g_block = nullptr;
bool g_busy = false;    // our own draw comes through the mod's hooks too
bool g_mapped = false;  // g_map is this frame's
bool g_seen = false, g_failed = false;  // g_seen: the game read its depth picture this frame
int g_tries = 0, g_age = 1000;
float g_side = 0.0f, g_scaleX = 1.0f;
unsigned g_frames = 0, g_flat = 0;
DWORD g_logTick = 0;

bool On() { return live_config::Get()->GetString("vr.second_eye") == "from_depth"; }

bool Recon() {
    static const bool on = live_config::Get()->GetBool("diagnostics.recon");
    return on;
}

void LogText(const char* what, const std::string& s) {
    for (size_t a = 0; a < s.size();) {
        size_t b = s.find('\n', a);
        if (b == std::string::npos) b = s.size();
        if (b > a) LOG_I("second_eye: %s %s", what, s.substr(a, b - a).c_str());
        a = b + 1;
    }
}

// developer look (diagnostics.recon): how the game keeps distance in the picture
void Describe(IDirect3DDevice9* d, IDirect3DPixelShader9* ps, IDirect3DBaseTexture9* t) {
    D3DSURFACE_DESC td{}, rd{}, dd{};
    if (t->GetType() == D3DRTYPE_TEXTURE) static_cast<IDirect3DTexture9*>(t)->GetLevelDesc(0, &td);
    IDirect3DSurface9 *rt = nullptr, *ds = nullptr;
    d->GetRenderTarget(0, &rt), d->GetDepthStencilSurface(&ds);
    if (rt) rt->GetDesc(&rd), rt->Release();
    if (ds) ds->GetDesc(&dd), ds->Release();
    const unsigned f = static_cast<unsigned>(td.Format);
    LOG_I("second_eye: depth picture %ux%u format %u (%c%c%c%c) usage %lx sampler %d | drawing into %ux%u format %d, depth buffer %ux%u format %d",
          td.Width, td.Height, f, f > 255 ? f & 0xFF : '-', f > 255 ? f >> 8 & 0xFF : '-', f > 255 ? f >> 16 & 0xFF : '-',
          f > 255 ? f >> 24 & 0xFF : '-', td.Usage, g_reg, rd.Width, rd.Height, rd.Format, dd.Width, dd.Height, dd.Format);
    UINT size = 0;
    ps->GetFunction(nullptr, &size);
    std::vector<uint32_t> code(size / 4 + 1);
    ps->GetFunction(code.data(), &size);
    for (const auto& e : shader_names::Read(code.data())) {
        float v[4] = {};
        if (e.set == 2) d->GetPixelShaderConstantF(e.reg, v, 1);
        LOG_I("second_eye:   %c%d x%d %s = %g %g %g %g", e.set == 3 ? 's' : e.set == 2 ? 'c' : '?', e.reg, e.count, e.name.c_str(), v[0], v[1], v[2], v[3]);
    }
    using Disassemble_t = HRESULT(WINAPI*)(const void*, SIZE_T, UINT, const char*, IUnknown**);
    static const auto dis = reinterpret_cast<Disassemble_t>(GetProcAddress(LoadLibraryW(L"d3dcompiler_47.dll"), "D3DDisassemble"));
    IUnknown* blob = nullptr;
    if (dis && SUCCEEDED(dis(code.data(), size, 0, nullptr, &blob)) && blob) {
        void** vt = *reinterpret_cast<void***>(blob);
        LogText("asm", static_cast<const char*>(reinterpret_cast<void*(STDMETHODCALLTYPE*)(IUnknown*)>(vt[3])(blob)));  // ID3DBlob::GetBufferPointer
        blob->Release();
    }
}

// One full-screen draw: s0 = `first`, s1 = `colour`, into `to`; the game's drawing state is put back.
bool Pass(IDirect3DDevice9* d, IDirect3DPixelShader9* shader, IDirect3DTexture9* first, IDirect3DTexture9* colour, IDirect3DTexture9* to) {
    float a = 0.0f, e = 0.0f;
    if (!camera_hook::MainCameraDepth(a, e) || g_side == 0.0f) return false;
    if (!g_block && FAILED(d->CreateStateBlock(D3DSBT_ALL, &g_block))) return false;
    g_block->Capture();
    IDirect3DSurface9 *rt = nullptr, *ds = nullptr, *out = nullptr;
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9* ps = nullptr;
    D3DVIEWPORT9 vp{};
    D3DSURFACE_DESC od{};
    d->GetRenderTarget(0, &rt), d->GetDepthStencilSurface(&ds), d->GetViewport(&vp);
    d->GetVertexShader(&vs), d->GetPixelShader(&ps);
    bool ok = SUCCEEDED(to->GetSurfaceLevel(0, &out));
    if (ok) {
        out->GetDesc(&od);
        d->SetRenderTarget(0, out), d->SetDepthStencilSurface(nullptr);
        d->SetVertexShader(nullptr), d->SetPixelShader(shader);
        d->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        const DWORD off[] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE, D3DRS_STENCILENABLE,
                             D3DRS_SCISSORTESTENABLE, D3DRS_SRGBWRITEENABLE, D3DRS_FOGENABLE, D3DRS_CLIPPLANEENABLE};
        for (DWORD s : off) d->SetRenderState(static_cast<D3DRENDERSTATETYPE>(s), 0);
        d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE), d->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
        d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        d->SetTexture(0, first), d->SetTexture(1, colour);
        for (DWORD s = 0; s < 2; ++s) {
            d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_MIRROR), d->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            d->SetSamplerState(s, D3DSAMP_MINFILTER, s && shader == g_psColour ? D3DTEXF_LINEAR : D3DTEXF_POINT);
            d->SetSamplerState(s, D3DSAMP_MAGFILTER, s && shader == g_psColour ? D3DTEXF_LINEAR : D3DTEXF_POINT);
            d->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE), d->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, 0);
        }
        // depth = a + e / distance, so a surface's shift 0.5 * scale * side / distance is a straight line in depth
        const float c[8] = {0.5f * g_scaleX * std::fabs(g_side) / e, a, g_side > 0.0f ? 1.0f : -1.0f, kMaxShift,
                            1.0f / static_cast<float>(g_mapW), live_config::Get()->GetBool("dev.show_second_eye_gaps") ? 1.0f : 0.0f,
                            1.0f / static_cast<float>(TileW(g_mapW)), 1.0f / static_cast<float>(TileH(g_mapH))};
        d->SetPixelShaderConstantF(0, c, 2);
        const float w = static_cast<float>(od.Width) - 0.5f, h = static_cast<float>(od.Height) - 0.5f;
        const float q[4][6] = {{-0.5f, -0.5f, 0, 1, 0, 0}, {w, -0.5f, 0, 1, 1, 0}, {-0.5f, h, 0, 1, 0, 1}, {w, h, 0, 1, 1, 1}};
        ok = SUCCEEDED(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(q[0])));
    }
    d->SetTexture(0, nullptr), d->SetTexture(1, nullptr);
    d->SetRenderTarget(0, rt), d->SetDepthStencilSurface(ds);
    d->SetVertexShader(vs), d->SetPixelShader(ps), d->SetViewport(&vp);  // through the mod's own hooks, which keep count
    g_block->Apply();
    if (rt) rt->Release();
    if (ds) ds->Release();
    if (vs) vs->Release();
    if (ps) ps->Release();
    if (out) out->Release();
    return ok;
}

}  // namespace

void NotePixelShader(const DWORD* code, IDirect3DPixelShader9* ps) {
    if (!code || !ps) return;
    const int reg = shader_names::SamplerOf(shader_names::Read(reinterpret_cast<const uint32_t*>(code)), "g_SceneDepthTex");
    if (reg >= 0) g_readers[ps] = reg;
    else g_readers.erase(ps);  // an address used again for another shader
}

void OnSetPixelShader(IDirect3DPixelShader9* ps) {
    const auto it = ps ? g_readers.find(ps) : g_readers.end();
    g_reg = it == g_readers.end() ? -1 : it->second;
}

void BeforeDraw(IDirect3DDevice9* d) {
    if (g_reg < 0 || (g_seen && !Recon()) || (!On() && !Recon())) return;
    IDirect3DBaseTexture9* t = nullptr;
    if (FAILED(d->GetTexture(g_reg, &t)) || !t) return;
    if (!g_seen && g_tries < 16 && t->GetType() == D3DRTYPE_TEXTURE) {
        ++g_tries;
        D3DSURFACE_DESC td{}, bd{};
        IDirect3DSurface9* back = nullptr;
        if (SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) && back) back->GetDesc(&bd), back->Release();
        static_cast<IDirect3DTexture9*>(t)->GetLevelDesc(0, &td);
        if (td.Format == kINTZ && td.Width == bd.Width && td.Height == bd.Height) {
            g_seen = true;
            if (g_depth != t) {
                if (g_depth) g_depth->Release();
                g_depth = static_cast<IDirect3DTexture9*>(t);
                g_depth->AddRef();
                LOG_I("second_eye: the game's depth picture found, %ux%u", td.Width, td.Height);
            }
        }
    }
    if (Recon() && g_logged < 4) {
        static std::unordered_map<IDirect3DPixelShader9*, bool> seen;
        IDirect3DPixelShader9* ps = nullptr;
        if (SUCCEEDED(d->GetPixelShader(&ps)) && ps) {
            if (!seen[ps]) seen[ps] = true, ++g_logged, Describe(d, ps, t);
            ps->Release();
        }
    }
    t->Release();
}

void OnPresent(bool pairInOne) {
    g_age = g_seen ? 0 : g_age + (g_age < 1000);
    g_seen = g_mapped = false;
    g_tries = 0;
    if (pairInOne) ++g_frames;
    const DWORD now = GetTickCount();
    if (now - g_logTick < 10000) return;
    if (g_frames) LOG_I("second_eye: last %.0f s %u pairs from one game picture, %u without depth (same picture for both eyes); eyes %.3f apart in the game's measure",
                        (now - g_logTick) / 1000.0, g_frames, g_flat, g_side);
    g_frames = g_flat = 0;
    g_logTick = now;
}

void OnPreReset() {
    if (g_depth) g_depth->Release(), g_depth = nullptr;
    if (g_block) g_block->Release(), g_block = nullptr;
    ReleaseMaps();
    g_mapped = false;
    g_age = 1000;
}

bool Usable() { return On() && g_age < 30 && !g_failed; }

void SetOtherEye(float side, float scaleX) { g_side = side, g_scaleX = scaleX; }

bool Make(IDirect3DDevice9* d, IDirect3DTexture9* from, IDirect3DTexture9* to) {
    if (!g_mapped) TakeDepth(d);  // never wiped in this picture
    const bool ok = g_mapped && Pass(d, g_psColour, g_map, from, to);
    if (!ok) ++g_flat;
    return ok;
}

void BeforeFinalFilter(IDirect3DDevice9* d) {
    if (!g_mapped && g_seen && tabletop::FramePairInOne()) TakeDepth(d);
}

bool WantsDepth(IDirect3DDevice9* d, DWORD clearFlags) {
    if (!(clearFlags & D3DCLEAR_ZBUFFER) || !g_seen || g_mapped || !g_depth || !tabletop::FramePairInOne()) return false;
    IDirect3DSurface9 *ds = nullptr, *mine = nullptr;
    d->GetDepthStencilSurface(&ds), g_depth->GetSurfaceLevel(0, &mine);
    const bool same = ds && ds == mine;
    if (ds) ds->Release();
    if (mine) mine->Release();
    return same;
}

void TakeDepth(IDirect3DDevice9* d) {
    if (!g_depth || !g_seen || g_failed || g_busy) return;
    D3DSURFACE_DESC dd{};
    g_depth->GetLevelDesc(0, &dd);
    if (g_map && (g_mapW != dd.Width || g_mapH != dd.Height)) ReleaseMaps();
    HRESULT hr = S_OK;
    const auto shader = [&](const BYTE* code, IDirect3DPixelShader9** ps) {
        if (SUCCEEDED(hr) && !*ps) hr = d->CreatePixelShader(reinterpret_cast<const DWORD*>(code), ps);
    };
    shader(kSecondEyeTiles, &g_psTiles), shader(kSecondEyeWindow, &g_psWindow), shader(kSecondEyeMap, &g_psMap), shader(kSecondEyeColour, &g_psColour);
    if (SUCCEEDED(hr) && !g_map) {
        const auto picture = [&](UINT w, UINT h, IDirect3DTexture9** t) {
            if (SUCCEEDED(hr)) hr = d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT, t, nullptr);
        };
        picture(dd.Width, dd.Height, &g_map), picture(TileW(dd.Width), TileH(dd.Height), &g_tiles), picture(TileW(dd.Width), TileH(dd.Height), &g_window);
        g_mapW = dd.Width, g_mapH = dd.Height;
    }
    if (FAILED(hr)) {
        g_failed = true;
        ReleaseMaps();
        LOG_E("second_eye: its shaders or picture were refused (0x%08lX); both eyes are drawn by the game again", hr);
        return;
    }
    g_busy = true;
    g_mapped = Pass(d, g_psTiles, g_depth, nullptr, g_tiles) && Pass(d, g_psWindow, g_tiles, nullptr, g_window) && Pass(d, g_psMap, g_depth, g_window, g_map);
    g_busy = false;
}

void Shot(IDirect3DDevice9* d, IDirect3DTexture9* left, IDirect3DTexture9* right) {
    static DWORD tick = 0;
    if (GetTickCount() - tick < 200) return;
    tick = GetTickCount();
    const std::wstring dir = entry::ModDir() + L"\\";
    if (GetFileAttributesW((dir + L"lhobvr_eyeshot").c_str()) == INVALID_FILE_ATTRIBUTES) return;
    DeleteFileW((dir + L"lhobvr_eyeshot").c_str());
    for (int i = 0; i < 2; ++i) {
        IDirect3DSurface9 *s = nullptr, *sys = nullptr;
        D3DSURFACE_DESC sd{};
        if (FAILED((i ? right : left)->GetSurfaceLevel(0, &s))) continue;
        s->GetDesc(&sd);
        D3DLOCKED_RECT r{};
        if (SUCCEEDED(d->CreateOffscreenPlainSurface(sd.Width, sd.Height, sd.Format, D3DPOOL_SYSTEMMEM, &sys, nullptr)) &&
            SUCCEEDED(d->GetRenderTargetData(s, sys)) && SUCCEEDED(sys->LockRect(&r, nullptr, D3DLOCK_READONLY))) {
            FILE* f = nullptr;
            if (_wfopen_s(&f, (dir + (i ? L"lhobvr_eye1.bmp" : L"lhobvr_eye0.bmp")).c_str(), L"wb") == 0 && f) {
                BITMAPFILEHEADER fh{};
                BITMAPINFOHEADER ih{};
                ih.biSize = sizeof(ih), ih.biWidth = sd.Width, ih.biHeight = -static_cast<LONG>(sd.Height);
                ih.biPlanes = 1, ih.biBitCount = 32, ih.biCompression = BI_RGB;
                fh.bfType = 0x4D42, fh.bfOffBits = sizeof(fh) + sizeof(ih), fh.bfSize = fh.bfOffBits + sd.Width * sd.Height * 4;
                fwrite(&fh, sizeof(fh), 1, f), fwrite(&ih, sizeof(ih), 1, f);
                for (UINT y = 0; y < sd.Height; ++y) fwrite(static_cast<const char*>(r.pBits) + static_cast<size_t>(r.Pitch) * y, 4, sd.Width, f);
                fclose(f);
            }
            sys->UnlockRect();
        }
        if (sys) sys->Release();
        s->Release();
    }
    LOG_I("second_eye: both eyes' pictures written (lhobvr_eye0.bmp, lhobvr_eye1.bmp)");
}

}  // namespace lhobvr::second_eye
