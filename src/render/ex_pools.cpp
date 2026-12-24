// vr.d3d9ex: the game's device is created as D3D9Ex so eye pictures can be
// shared with the headset host on the GPU (BUG-001). D3D9Ex has no
// D3DPOOL_MANAGED; this game creates ~2,500 managed textures and ~1,800
// managed vertex/index buffers (dev.ex_survey, 2026-12-12) and locks them only
// while loading. Stand-ins, chosen so the game's own calls keep working:
//   - textures (2D, cube, volume): D3DPOOL_DEFAULT + D3DUSAGE_DYNAMIC, which an
//     Ex device lets the CPU lock like a managed one
//   - vertex/index buffers: D3DPOOL_DEFAULT (lockable as they are)
// An Ex device never loses DEFAULT-pool resources, so nothing needs restoring.
// If a stand-in can't be created the call is retried without DYNAMIC, and the
// failure is logged (never silent).
#include "diagnostics/gpu_time.h"
#include "render/ex_pools.h"

#include <windows.h>
#include <psapi.h>
#include <d3d9.h>
#include <intrin.h>

#include "MinHook.h"
#include "core/config.h"
#include "core/entry.h"
#include "diagnostics/log.h"

#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <new>
#include <unordered_map>
#include <vector>

namespace lhobvr::ex_pools {
namespace {

using CreateTex_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                                IDirect3DTexture9**, HANDLE*);
using CreateVol_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                                IDirect3DVolumeTexture9**, HANDLE*);
using CreateCube_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                                 IDirect3DCubeTexture9**, HANDLE*);
using CreateVb_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer9**,
                                               HANDLE*);
using CreateIb_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, UINT, DWORD, D3DFORMAT, D3DPOOL,
                                               IDirect3DIndexBuffer9**, HANDLE*);
CreateTex_t g_tex = nullptr;
CreateVol_t g_vol = nullptr;
CreateCube_t g_cube = nullptr;
CreateVb_t g_vb = nullptr;
CreateIb_t g_ib = nullptr;
volatile LONG g_converted = 0, g_failed = 0, g_unlockable = 0, g_lockFails = 0;
bool g_on = false;

// Cost watch (BUG-008 stutter): time spent creating stand-ins and in the
// game's locks/unlocks, per 10 s and per game frame. Microseconds.
enum { kTex, kVol, kCube, kVb, kIb, kLockVb, kLockIb, kLockTex, kUnlock, kCost };
const char* const kCostName[kCost] = {"tex", "vol", "cube", "vb", "ib", "lock vb", "lock ib", "lock tex", "unlock"};
volatile LONG64 g_costUs[kCost] = {}, g_costN[kCost] = {}, g_frameCreates = 0, g_frameCreateUs = 0, g_frameLockUs = 0;
volatile LONG64 g_costMaxUs[kCost] = {};
double g_qpcToUs = 0.0;
DWORD g_deviceThread = 0;
volatile LONG g_offThread[kCost] = {};
struct CostTimer {
    int k;
    LARGE_INTEGER t0;
    explicit CostTimer(int kind) : k(kind) { QueryPerformanceCounter(&t0); }
    ~CostTimer() {
        LARGE_INTEGER t1;
        QueryPerformanceCounter(&t1);
        const LONG64 us = static_cast<LONG64>((t1.QuadPart - t0.QuadPart) * g_qpcToUs);
        InterlockedAdd64(&g_costUs[k], us);
        InterlockedIncrement64(&g_costN[k]);
        if (GetCurrentThreadId() != g_deviceThread) InterlockedIncrement(&g_offThread[k]);
        LONG64 m = g_costMaxUs[k];
        while (us > m && InterlockedCompareExchange64(&g_costMaxUs[k], us, m) != m) m = g_costMaxUs[k];
        if (k <= kIb) {
            InterlockedIncrement64(&g_frameCreates);
            gpu_time::Note(4, 1);
            InterlockedAdd64(&g_frameCreateUs, us);
        } else {
            InterlockedAdd64(&g_frameLockUs, us);
        }
    }
};

// Dynamic textures can't also generate their own mipmaps.
DWORD TexUsage(DWORD u) { return (u & D3DUSAGE_AUTOGENMIPMAP) ? u : (u | D3DUSAGE_DYNAMIC); }

// A stand-in without DYNAMIC can't be locked by the CPU on an Ex device: if
// the game later locks it, the lock fails (BUG-010 suspect). Logged.
void Unlockable(const char* what, DWORD u, UINT a, UINT b, D3DFORMAT f, HRESULT first) {
    const LONG n = InterlockedIncrement(&g_unlockable);
    if (n <= 20)
        LOG_W("ex_pools: managed %s %ux%u fmt=%d usage=0x%lX got a stand-in the CPU can't lock (%s, 0x%08lX)", what, a, b, f,
              u, (u & D3DUSAGE_AUTOGENMIPMAP) ? "auto mipmaps" : "dynamic refused", first);
}

void Failed(const char* what, HRESULT hr, UINT a, UINT b, D3DFORMAT f) {
    if (InterlockedIncrement(&g_failed) <= 20)
        LOG_W("ex_pools: managed %s %ux%u fmt=%d could not be created on the Ex device (0x%08lX)", what, a, b, f, hr);
}

// render.buffer_staging (BUG-013 judder): in the stock game, managed vertex
// and index buffers keep a copy in memory and the game's frequent READ locks
// (~2,300 a second while playing) read that copy for free. The Ex stand-ins
// live on the graphics card only, so every read lock waited for the GPU to
// finish with the buffer (up to 12 ms in one eye's frame, worse at high
// supersampling). Each stand-in gets its memory copy back: the game's locks
// return the copy; after a writing lock the changed range is sent to the card.
const GUID kBufShadow = {0x6a1b2c3d, 0x4e5f, 0x4a1b, {0x9c, 0x1d, 0x2e, 0x3f, 0x40, 0x51, 0x62, 0x03}};
bool g_bufStaging = false;
volatile LONG64 g_shadowBytes = 0, g_shadowReads = 0, g_shadowWrites = 0, g_shadowSentBytes = 0;
volatile LONG g_shadowCount = 0, g_shadowSkipped = 0;
struct Shadow;
// buffer -> its copy, without asking the D3D runtime (its calls take the
// device lock, which the drawing thread holds for long stretches)
SRWLOCK g_shLock = SRWLOCK_INIT;
std::unordered_map<const void*, Shadow*> g_shadows;
struct Shadow final : IUnknown {
    volatile LONG ref = 1;
    const void* owner = nullptr;
    std::vector<unsigned char> mem;
    SRWLOCK lk = SRWLOCK_INIT;
    UINT lo = 0, hi = 0;  // range written by open locks
    int open = 0;         // locks not yet unlocked
    explicit Shadow(UINT n) : mem(n, 0) {
        InterlockedAdd64(&g_shadowBytes, n);
        InterlockedIncrement(&g_shadowCount);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref); }
    ULONG STDMETHODCALLTYPE Release() override {
        const LONG r = InterlockedDecrement(&ref);
        if (r == 0) {  // the buffer was freed (it held the last reference)
            AcquireSRWLockExclusive(&g_shLock);
            auto it = g_shadows.find(owner);
            if (it != g_shadows.end() && it->second == this) g_shadows.erase(it);
            ReleaseSRWLockExclusive(&g_shLock);
            InterlockedAdd64(&g_shadowBytes, -static_cast<LONG64>(mem.size()));
            InterlockedDecrement(&g_shadowCount);
            delete this;
        }
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** p) override {
        if (id == __uuidof(IUnknown)) {
            *p = this;
            AddRef();
            return S_OK;
        }
        *p = nullptr;
        return E_NOINTERFACE;
    }
};
bool LowAddressSpace() {
    static volatile LONG checks = 0;
    static bool low = false;
    if ((InterlockedIncrement(&checks) & 63) == 1) {
        MEMORYSTATUSEX ms{sizeof(ms)};
        if (GlobalMemoryStatusEx(&ms)) {
            const bool now = ms.ullTotalVirtual - ms.ullAvailVirtual > (1600ull << 20);
            if (now && !low) LOG_W("ex_pools: game address space over 1600 MB - new buffers get no memory copy (render.buffer_staging paused)");
            low = now;
        }
    }
    return low;
}
template <class B> void GiveShadow(B* b, UINT len) {
    if (!g_bufStaging || !b || len == 0) return;
    if (LowAddressSpace()) {
        InterlockedIncrement(&g_shadowSkipped);
        return;
    }
    Shadow* sh = new (std::nothrow) Shadow(len);
    if (!sh) return;
    sh->owner = b;
    AcquireSRWLockExclusive(&g_shLock);
    g_shadows[b] = sh;
    ReleaseSRWLockExclusive(&g_shLock);
    b->SetPrivateData(kBufShadow, static_cast<IUnknown*>(sh), sizeof(IUnknown*), D3DSPD_IUNKNOWN);  // the buffer keeps (and frees) it
    sh->Release();
}
template <class B> Shadow* ShadowOf(B* b) {  // AddRef'd, or null
    if (!g_bufStaging) return nullptr;
    Shadow* sh = nullptr;
    AcquireSRWLockShared(&g_shLock);
    auto it = g_shadows.find(b);
    if (it != g_shadows.end()) sh = it->second, sh->AddRef();
    ReleaseSRWLockShared(&g_shLock);
    return sh;
}

// render.texture_staging (BUG-008 stutter): the game fills its textures on a
// loading thread. Locking the stand-ins (GPU memory) there goes through the
// graphics driver (~0.17 ms each, up to 9 ms) and holds up the drawing
// thread, so while new things load (after loading screens and cutscenes,
// walking into new parts) eye pictures miss the headset. Like the managed
// pool the game was written for: each stand-in gets a plain memory copy
// (SYSTEMMEM texture, made at its first lock and kept with the texture as
// private data); the game's locks go to the copy, and each finished level is
// sent to the stand-in on the drawing thread - before the next texture is
// bound, and at every Present.
// {6A1B2C3D-...}: marks a stand-in; holds its memory copy
const GUID kStandInMark = {0x6a1b2c3d, 0x4e5f, 0x4a1b, {0x9c, 0x1d, 0x2e, 0x3f, 0x40, 0x51, 0x62, 0x01}};
const GUID kStandInCopy = {0x6a1b2c3d, 0x4e5f, 0x4a1b, {0x9c, 0x1d, 0x2e, 0x3f, 0x40, 0x51, 0x62, 0x02}};
bool g_staging = false;
IDirect3DDevice9* g_dev = nullptr;
struct Upload {
    IDirect3DTexture9* dst;
    IDirect3DTexture9* src;
    UINT level;
};
SRWLOCK g_upLock = SRWLOCK_INIT;
std::vector<Upload> g_uploads;
volatile LONG g_pending = 0, g_upFails = 0;
volatile LONG64 g_upDone = 0, g_upUs = 0, g_copyBytes = 0;

// The texture's memory copy (AddRef'd), made if `make` and it is a stand-in.
// Made only at a whole-level writing lock, so a texture filled some other way
// first (a surface lock) is never overwritten from an empty copy; such a
// texture is marked and keeps being filled directly.
IDirect3DTexture9* CopyOf(IDirect3DTexture9* t, bool make, bool wholeWrite = false) {
    IUnknown* u = nullptr;
    DWORD sz = sizeof(u);
    if (SUCCEEDED(t->GetPrivateData(kStandInCopy, &u, &sz)) && u) return static_cast<IDirect3DTexture9*>(u);
    if (!make) return nullptr;
    DWORD mark = 0;
    sz = sizeof(mark);
    if (FAILED(t->GetPrivateData(kStandInMark, &mark, &sz)) || mark != 1) return nullptr;
    if (!wholeWrite) {
        mark = 2;
        t->SetPrivateData(kStandInMark, &mark, sizeof(mark), 0);
        return nullptr;
    }
    // 32-bit game (2 GB, not large-address-aware): the copies cost address
    // space, like the managed pool's own copies did. Near the limit, new
    // textures are filled directly instead (slower, never out of memory).
    static volatile LONG checks = 0;
    static bool lowSpace = false;
    if ((InterlockedIncrement(&checks) & 63) == 1) {
        MEMORYSTATUSEX ms{sizeof(ms)};
        if (GlobalMemoryStatusEx(&ms)) {
            const bool low = ms.ullTotalVirtual - ms.ullAvailVirtual > (1600ull << 20);
            if (low && !lowSpace)
                LOG_W("ex_pools: game address space over 1600 MB - new textures are filled directly (render.texture_staging paused)");
            lowSpace = low;
        }
    }
    if (lowSpace) {  // this texture stays filled directly from now on
        mark = 2;
        t->SetPrivateData(kStandInMark, &mark, sizeof(mark), 0);
        return nullptr;
    }
    D3DSURFACE_DESC d{};
    if (FAILED(t->GetLevelDesc(0, &d))) return nullptr;
    IDirect3DTexture9* c = nullptr;
    const HRESULT hr = g_tex(g_dev, d.Width, d.Height, t->GetLevelCount(), 0, d.Format, D3DPOOL_SYSTEMMEM, &c, nullptr);
    if (FAILED(hr) || !c) {
        if (InterlockedIncrement(&g_upFails) <= 10)
            LOG_W("ex_pools: no memory copy for a %ux%u fmt=%d texture (0x%08lX) - it is filled directly", d.Width, d.Height,
                  d.Format, hr);
        mark = 2;  // don't try again
        t->SetPrivateData(kStandInMark, &mark, sizeof(mark), 0);
        return nullptr;
    }
    t->SetPrivateData(kStandInCopy, c, sizeof(IUnknown*), D3DSPD_IUNKNOWN);  // the texture keeps (and frees) it
    return c;  // our reference goes to the caller
}

// Drawing thread only.
void FlushUploads() {
    if (!g_pending) return;
    std::vector<Upload> work;
    AcquireSRWLockExclusive(&g_upLock);
    work.swap(g_uploads);
    g_pending = 0;
    ReleaseSRWLockExclusive(&g_upLock);
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    for (const Upload& u : work) {
        IDirect3DSurface9 *from = nullptr, *to = nullptr;
        HRESULT hr = u.src->GetSurfaceLevel(u.level, &from);
        if (SUCCEEDED(hr)) hr = u.dst->GetSurfaceLevel(u.level, &to);
        if (SUCCEEDED(hr)) hr = g_dev->UpdateSurface(from, nullptr, to, nullptr);
        if (SUCCEEDED(hr)) {  // diagnostics.gpu_spikes: what each frame sends
            D3DSURFACE_DESC d{};
            from->GetDesc(&d);
            const bool dxt1 = d.Format == D3DFMT_DXT1;
            const bool dxt = dxt1 || d.Format == D3DFMT_DXT2 || d.Format == D3DFMT_DXT3 || d.Format == D3DFMT_DXT4 || d.Format == D3DFMT_DXT5;
            gpu_time::Note(0, 1);
            gpu_time::Note(1, dxt ? (dxt1 ? d.Width * d.Height / 2 : d.Width * d.Height) : 4LL * d.Width * d.Height);
        }
        if (FAILED(hr) && InterlockedIncrement(&g_upFails) <= 10) {
            D3DSURFACE_DESC d{};
            u.src->GetLevelDesc(u.level, &d);
            LOG_E("ex_pools: sending a filled texture (%ux%u fmt=%d level %u) to the graphics card FAILED (0x%08lX)", d.Width,
                  d.Height, d.Format, u.level, hr);
        }
        if (from) from->Release();
        if (to) to->Release();
        u.src->Release();
        u.dst->Release();
    }
    QueryPerformanceCounter(&t1);
    InterlockedAdd64(&g_upDone, static_cast<LONG64>(work.size()));
    InterlockedAdd64(&g_upUs, static_cast<LONG64>((t1.QuadPart - t0.QuadPart) * g_qpcToUs));
}

using SetTexture_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, DWORD, IDirect3DBaseTexture9*);
SetTexture_t g_setTexture = nullptr;
HRESULT STDMETHODCALLTYPE HSetTexture(IDirect3DDevice9* d, DWORD stage, IDirect3DBaseTexture9* t) {
    if (g_pending && GetCurrentThreadId() == g_deviceThread) FlushUploads();
    return g_setTexture(d, stage, t);
}

HRESULT STDMETHODCALLTYPE HTex(IDirect3DDevice9* d, UINT w, UINT h, UINT lv, DWORD u, D3DFORMAT f, D3DPOOL p,
                               IDirect3DTexture9** t, HANDLE* s) {
    if (p != D3DPOOL_MANAGED) return g_tex(d, w, h, lv, u, f, p, t, s);
    InterlockedIncrement(&g_converted);
    CostTimer ct(kTex);
    HRESULT hr = g_tex(d, w, h, lv, TexUsage(u), f, D3DPOOL_DEFAULT, t, s);
    const HRESULT first = hr;
    if (FAILED(hr)) hr = g_tex(d, w, h, lv, u, f, D3DPOOL_DEFAULT, t, s);
    if (SUCCEEDED(hr) && (FAILED(first) || (u & D3DUSAGE_AUTOGENMIPMAP))) Unlockable("texture", u, w, h, f, first);
    if (FAILED(hr)) Failed("texture", hr, w, h, f);
    if (SUCCEEDED(hr) && g_staging && t && *t && !(u & D3DUSAGE_AUTOGENMIPMAP)) {
        const DWORD mark = 1;
        (*t)->SetPrivateData(kStandInMark, &mark, sizeof(mark), 0);
    }
    return hr;
}
HRESULT STDMETHODCALLTYPE HVol(IDirect3DDevice9* d, UINT w, UINT h, UINT dp, UINT lv, DWORD u, D3DFORMAT f, D3DPOOL p,
                               IDirect3DVolumeTexture9** t, HANDLE* s) {
    if (p != D3DPOOL_MANAGED) return g_vol(d, w, h, dp, lv, u, f, p, t, s);
    InterlockedIncrement(&g_converted);
    CostTimer ct(kVol);
    HRESULT hr = g_vol(d, w, h, dp, lv, TexUsage(u), f, D3DPOOL_DEFAULT, t, s);
    const HRESULT first = hr;
    if (FAILED(hr)) hr = g_vol(d, w, h, dp, lv, u, f, D3DPOOL_DEFAULT, t, s);
    if (SUCCEEDED(hr) && (FAILED(first) || (u & D3DUSAGE_AUTOGENMIPMAP))) Unlockable("volume texture", u, w, h, f, first);
    if (FAILED(hr)) Failed("volume texture", hr, w, h, f);
    return hr;
}
HRESULT STDMETHODCALLTYPE HCube(IDirect3DDevice9* d, UINT e, UINT lv, DWORD u, D3DFORMAT f, D3DPOOL p,
                                IDirect3DCubeTexture9** t, HANDLE* s) {
    if (p != D3DPOOL_MANAGED) return g_cube(d, e, lv, u, f, p, t, s);
    InterlockedIncrement(&g_converted);
    CostTimer ct(kCube);
    HRESULT hr = g_cube(d, e, lv, TexUsage(u), f, D3DPOOL_DEFAULT, t, s);
    const HRESULT first = hr;
    if (FAILED(hr)) hr = g_cube(d, e, lv, u, f, D3DPOOL_DEFAULT, t, s);
    if (SUCCEEDED(hr) && (FAILED(first) || (u & D3DUSAGE_AUTOGENMIPMAP))) Unlockable("cube texture", u, e, e, f, first);
    if (FAILED(hr)) Failed("cube texture", hr, e, e, f);
    return hr;
}
HRESULT STDMETHODCALLTYPE HVb(IDirect3DDevice9* d, UINT len, DWORD u, DWORD fvf, D3DPOOL p, IDirect3DVertexBuffer9** b,
                              HANDLE* s) {
    if (p != D3DPOOL_MANAGED) return g_vb(d, len, u, fvf, p, b, s);
    InterlockedIncrement(&g_converted);
    CostTimer ct(kVb);
    const HRESULT hr = g_vb(d, len, u, fvf, D3DPOOL_DEFAULT, b, s);
    if (FAILED(hr)) Failed("vertex buffer", hr, len, 1, D3DFMT_UNKNOWN);
    else GiveShadow(*b, len);
    return hr;
}
HRESULT STDMETHODCALLTYPE HIb(IDirect3DDevice9* d, UINT len, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DIndexBuffer9** b,
                              HANDLE* s) {
    if (p != D3DPOOL_MANAGED) return g_ib(d, len, u, f, p, b, s);
    InterlockedIncrement(&g_converted);
    CostTimer ct(kIb);
    const HRESULT hr = g_ib(d, len, u, f, D3DPOOL_DEFAULT, b, s);
    if (FAILED(hr)) Failed("index buffer", hr, len, 1, f);
    else GiveShadow(*b, len);
    return hr;
}

// Lock watch (diagnostics, BUG-010): how the game locks buffers/textures on
// the Ex device - read-only locks would read stand-in memory the CPU can't
// rely on. Counts per kind, read-only locks with their caller (first 12).
using VbLock_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DVertexBuffer9*, UINT, UINT, void**, DWORD);
using IbLock_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DIndexBuffer9*, UINT, UINT, void**, DWORD);
using TexLock_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DTexture9*, UINT, D3DLOCKED_RECT*, const RECT*, DWORD);
VbLock_t g_vbLock = nullptr;
IbLock_t g_ibLock = nullptr;
TexLock_t g_texLock = nullptr;
volatile LONG g_locks[3] = {}, g_readLocks[3] = {}, g_readShown = 0;
const char* const kKind[3] = {"vertex buffer", "index buffer", "texture"};

void NoteLock(int k, DWORD fl, void* caller, IDirect3DResource9* r) {
    InterlockedIncrement(&g_locks[k]);
    if (!(fl & D3DLOCK_READONLY)) return;
    InterlockedIncrement(&g_readLocks[k]);
    if (g_readShown < 12 && InterlockedIncrement(&g_readShown) <= 12) {
        DWORD pool = 0;
        if (k == 0) { D3DVERTEXBUFFER_DESC d{}; static_cast<IDirect3DVertexBuffer9*>(r)->GetDesc(&d); pool = d.Pool; }
        if (k == 1) { D3DINDEXBUFFER_DESC d{}; static_cast<IDirect3DIndexBuffer9*>(r)->GetDesc(&d); pool = d.Pool; }
        LOG_W("ex_pools: game READ-locks a %s (pool %lu, flags 0x%lX) from %p", kKind[k], pool, fl, caller);
    }
}
void LockFailed(int k, HRESULT hr, DWORD fl, void* caller) {
    if (InterlockedIncrement(&g_lockFails) <= 20)
        LOG_E("ex_pools: the game's lock of a %s FAILED (0x%08lX, flags 0x%lX) from %p - it may write through a bad pointer",
              kKind[k], hr, fl, caller);
}
// The game's lock of a buffer with a memory copy: hand out the copy.
template <class B> bool ShadowLock(B* b, UINT o, UINT n, void** p, DWORD fl) {
    Shadow* sh = ShadowOf(b);
    if (!sh) return false;
    const UINT size = static_cast<UINT>(sh->mem.size());
    if (n == 0) n = o < size ? size - o : 0;
    const bool ok = p && o < size && n <= size - o;
    if (ok) {
        *p = sh->mem.data() + o;
        AcquireSRWLockExclusive(&sh->lk);
        if (!(fl & D3DLOCK_READONLY)) {
            if (sh->hi <= sh->lo) sh->lo = o, sh->hi = o + n;
            else sh->lo = (std::min)(sh->lo, o), sh->hi = (std::max)(sh->hi, o + n);
        }
        ++sh->open;
        ReleaseSRWLockExclusive(&sh->lk);
        InterlockedIncrement64((fl & D3DLOCK_READONLY) ? &g_shadowReads : &g_shadowWrites);
    }
    sh->Release();
    return ok;
}
// Its unlock: when the last open lock closes, send what was written.
template <class B, class L, class U> bool ShadowUnlock(B* b, L realLock, U realUnlock) {
    Shadow* sh = ShadowOf(b);
    if (!sh) return false;
    UINT lo = 0, hi = 0;
    bool any = false;
    AcquireSRWLockExclusive(&sh->lk);
    if (sh->open > 0) {
        any = true;
        if (--sh->open == 0 && sh->hi > sh->lo) lo = sh->lo, hi = sh->hi, sh->lo = sh->hi = 0;
    }
    ReleaseSRWLockExclusive(&sh->lk);
    if (hi > lo) {
        void* dst = nullptr;
        if (SUCCEEDED(realLock(b, lo, hi - lo, &dst, 0)) && dst) {
            memcpy(dst, sh->mem.data() + lo, hi - lo);
            realUnlock(b);
            InterlockedAdd64(&g_shadowSentBytes, hi - lo);
            gpu_time::Note(2, 1);
            gpu_time::Note(3, hi - lo);
        } else {
            LockFailed(0, E_FAIL, 0, nullptr);
        }
    }
    sh->Release();
    return any;  // not ours (a lock from before the copy existed) -> the real unlock
}
HRESULT STDMETHODCALLTYPE HVbLock(IDirect3DVertexBuffer9* b, UINT o, UINT n, void** p, DWORD fl) {
    NoteLock(0, fl, _ReturnAddress(), b);
    CostTimer ct(kLockVb);
    if (ShadowLock(b, o, n, p, fl)) return D3D_OK;
    const HRESULT hr = g_vbLock(b, o, n, p, fl);
    if (FAILED(hr)) LockFailed(0, hr, fl, _ReturnAddress());
    return hr;
}
HRESULT STDMETHODCALLTYPE HIbLock(IDirect3DIndexBuffer9* b, UINT o, UINT n, void** p, DWORD fl) {
    NoteLock(1, fl, _ReturnAddress(), b);
    CostTimer ct(kLockIb);
    if (ShadowLock(b, o, n, p, fl)) return D3D_OK;
    const HRESULT hr = g_ibLock(b, o, n, p, fl);
    if (FAILED(hr)) LockFailed(1, hr, fl, _ReturnAddress());
    return hr;
}
// dev.texture_dump (D-026, local analysis only - never shipped): when the game
// finishes filling a texture (unlock of level 0), its pixels are written to
// lhobvr-texdump\NNNNN_WxH_fmt.dds in the game folder. Used to find the game's
// font so "Return To Play Area" can be drawn in it on this PC.
using TexUnlock_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DTexture9*, UINT);
TexUnlock_t g_texUnlock = nullptr;
bool g_dumpOn = false;
bool g_fontOn = false;  // play.return_to_area: look for the game's font (game_font.cpp)
SRWLOCK g_dumpLock = SRWLOCK_INIT;
struct OpenLock {
    IDirect3DTexture9* t;
    void* bits;
    INT pitch;
};
OpenLock g_open[16] = {};
LONG g_dumped = 0;

void WriteDds(IDirect3DTexture9* t, const void* bits, INT pitch) {
    D3DSURFACE_DESC d{};
    if (FAILED(t->GetLevelDesc(0, &d))) return;
    DWORD fourcc = 0, bpp = 0, blockBytes = 0;
    switch (d.Format) {
        case D3DFMT_DXT1: fourcc = '1TXD', blockBytes = 8; break;
        case D3DFMT_DXT3: fourcc = '3TXD', blockBytes = 16; break;
        case D3DFMT_DXT5: fourcc = '5TXD', blockBytes = 16; break;
        case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: bpp = 32; break;
        default: return;
    }
    if (d.Width < 64 || d.Height < 64) return;
    const LONG n = InterlockedIncrement(&g_dumped);
    if (n > 4000) return;
    const UINT rows = blockBytes ? (d.Height + 3) / 4 : d.Height;
    const UINT rowBytes = blockBytes ? ((d.Width + 3) / 4) * blockBytes : d.Width * 4;
    wchar_t path[MAX_PATH];
    swprintf_s(path, L"%s\\lhobvr-texdump", entry::ModDir().c_str());
    CreateDirectoryW(path, nullptr);
    swprintf_s(path, L"%s\\lhobvr-texdump\\%05ld_%ux%u_%u.dds", entry::ModDir().c_str(), n, d.Width, d.Height,
               static_cast<unsigned>(d.Format));
    FILE* f = nullptr;
    if (_wfopen_s(&f, path, L"wb") != 0 || !f) return;
    DWORD h[32] = {};
    h[0] = 0x20534444;  // "DDS "
    h[1] = 124;
    h[2] = 0x1 | 0x2 | 0x4 | 0x1000 | (blockBytes ? 0x80000 : 0x8);
    h[3] = d.Height;
    h[4] = d.Width;
    h[5] = blockBytes ? rowBytes * rows : rowBytes;
    h[19] = 32;  // pixel format size
    if (blockBytes) {
        h[20] = 0x4;  // FOURCC
        h[21] = fourcc;
    } else {
        h[20] = 0x41;  // RGB | ALPHAPIXELS
        h[22] = 32, h[23] = 0x00FF0000, h[24] = 0x0000FF00, h[25] = 0x000000FF, h[26] = 0xFF000000;
    }
    h[27] = 0x1000;  // TEXTURE
    fwrite(h, 4, 32, f);
    const auto* src = static_cast<const uint8_t*>(bits);
    for (UINT y = 0; y < rows; ++y) fwrite(src + static_cast<size_t>(y) * pitch, 1, rowBytes, f);
    fclose(f);
}

HRESULT STDMETHODCALLTYPE HTexLock(IDirect3DTexture9* t, UINT lv, D3DLOCKED_RECT* r, const RECT* rc, DWORD fl) {
    NoteLock(2, fl, _ReturnAddress(), nullptr);
    HRESULT hr;
    {
        CostTimer ct(kLockTex);
        IDirect3DTexture9* c = g_staging ? CopyOf(t, true, !rc && !(fl & D3DLOCK_READONLY)) : nullptr;
        if (c) {  // fill the memory copy; sent to the graphics card after the unlock
            hr = c->LockRect(lv, r, rc, fl & ~(D3DLOCK_DISCARD | D3DLOCK_NOOVERWRITE | D3DLOCK_DONOTWAIT));
            c->Release();
        } else {
            hr = g_texLock(t, lv, r, rc, fl);
        }
    }
    if (FAILED(hr)) LockFailed(2, hr, fl, _ReturnAddress());
    bool track = g_dumpOn;
    if (!track && g_fontOn && SUCCEEDED(hr) && lv == 0 && !rc) {
        D3DSURFACE_DESC d{};
        track = SUCCEEDED(t->GetLevelDesc(0, &d)) && d.Width == 512 && d.Height == 512 && d.Format == D3DFMT_DXT5;
    }
    if (track && SUCCEEDED(hr) && lv == 0 && !rc && r && !(fl & D3DLOCK_READONLY)) {
        AcquireSRWLockExclusive(&g_dumpLock);
        for (auto& o : g_open)
            if (!o.t) {
                o = {t, r->pBits, r->Pitch};
                break;
            }
        ReleaseSRWLockExclusive(&g_dumpLock);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE HTexUnlock(IDirect3DTexture9* t, UINT lv) {
    if ((g_dumpOn || g_fontOn) && lv == 0) {
        OpenLock o{};
        AcquireSRWLockExclusive(&g_dumpLock);
        for (auto& e : g_open)
            if (e.t == t) {
                o = e;
                e = {};
                break;
            }
        ReleaseSRWLockExclusive(&g_dumpLock);
        if (o.t) {  // still locked: the pixels are readable
            if (g_dumpOn) WriteDds(t, o.bits, o.pitch);
            D3DSURFACE_DESC d{};
            if (g_fontOn && SUCCEEDED(t->GetLevelDesc(0, &d)))
                (void)d;  // Harry Potter read its font here (game_font); not ported
        }
    }
    CostTimer ct(kUnlock);
    if (g_staging) {
        if (IDirect3DTexture9* c = CopyOf(t, false)) {
            const HRESULT hr = c->UnlockRect(lv);
            if (SUCCEEDED(hr)) {
                t->AddRef();  // both stay alive until the upload (c's reference moves into the queue)
                AcquireSRWLockExclusive(&g_upLock);
                g_uploads.push_back({t, c, lv});
                g_pending = 1;
                ReleaseSRWLockExclusive(&g_upLock);
            } else {
                c->Release();
            }
            return hr;
        }
    }
    return g_texUnlock(t, lv);
}
using VbUnlock_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DVertexBuffer9*);
VbUnlock_t g_vbUnlock = nullptr;
HRESULT STDMETHODCALLTYPE HVbUnlock(IDirect3DVertexBuffer9* b) {
    CostTimer ct(kUnlock);
    if (ShadowUnlock(b, g_vbLock, g_vbUnlock)) return D3D_OK;
    return g_vbUnlock(b);
}
using IbUnlock_t = HRESULT(STDMETHODCALLTYPE*)(IDirect3DIndexBuffer9*);
IbUnlock_t g_ibUnlock = nullptr;
HRESULT STDMETHODCALLTYPE HIbUnlock(IDirect3DIndexBuffer9* b) {
    CostTimer ct(kUnlock);
    if (ShadowUnlock(b, g_ibLock, g_ibUnlock)) return D3D_OK;
    return g_ibUnlock(b);
}

int Hook(void* target, void* detour, void** orig) {
    MH_STATUS s = MH_CreateHook(target, detour, orig);
    if (s == MH_OK) s = MH_EnableHook(target);
    return s == MH_OK ? 1 : 0;
}

}  // namespace

bool Install(IDirect3DDevice9* dev) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpcToUs = 1e6 / static_cast<double>(f.QuadPart);
    g_deviceThread = GetCurrentThreadId();
    g_dev = dev;
    g_staging = live_config::Get()->GetBool("render.texture_staging");
    g_bufStaging = live_config::Get()->GetBool("render.buffer_staging");
    void** vt = *reinterpret_cast<void***>(dev);
    int n = 0;
    n += Hook(vt[23], reinterpret_cast<void*>(&HTex), reinterpret_cast<void**>(&g_tex));
    n += Hook(vt[24], reinterpret_cast<void*>(&HVol), reinterpret_cast<void**>(&g_vol));
    n += Hook(vt[25], reinterpret_cast<void*>(&HCube), reinterpret_cast<void**>(&g_cube));
    n += Hook(vt[26], reinterpret_cast<void*>(&HVb), reinterpret_cast<void**>(&g_vb));
    n += Hook(vt[27], reinterpret_cast<void*>(&HIb), reinterpret_cast<void**>(&g_ib));
    g_on = n == 5;
    if (g_on && g_staging && !Hook(vt[65], reinterpret_cast<void*>(&HSetTexture), reinterpret_cast<void**>(&g_setTexture))) {
        g_staging = false;
        LOG_E("ex_pools: render.texture_staging off - could not hook SetTexture");
    }
    if (g_on) {  // lock watch: hook the shared Lock entries via one throwaway object each
        IDirect3DVertexBuffer9* vb = nullptr;
        IDirect3DIndexBuffer9* ib = nullptr;
        IDirect3DTexture9* tx = nullptr;
        if (SUCCEEDED(g_vb(dev, 64, 0, 0, D3DPOOL_DEFAULT, &vb, nullptr)))
            Hook((*reinterpret_cast<void***>(vb))[11], reinterpret_cast<void*>(&HVbLock), reinterpret_cast<void**>(&g_vbLock)),
                Hook((*reinterpret_cast<void***>(vb))[12], reinterpret_cast<void*>(&HVbUnlock), reinterpret_cast<void**>(&g_vbUnlock)),
                vb->Release();
        if (SUCCEEDED(g_ib(dev, 64, 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &ib, nullptr)))
            Hook((*reinterpret_cast<void***>(ib))[11], reinterpret_cast<void*>(&HIbLock), reinterpret_cast<void**>(&g_ibLock)),
                Hook((*reinterpret_cast<void***>(ib))[12], reinterpret_cast<void*>(&HIbUnlock), reinterpret_cast<void**>(&g_ibUnlock)),
                ib->Release();
        if (!g_vbLock || !g_vbUnlock || !g_ibLock || !g_ibUnlock) g_bufStaging = false;
        if (SUCCEEDED(g_tex(dev, 4, 4, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tx, nullptr)))
        {
            Hook((*reinterpret_cast<void***>(tx))[19], reinterpret_cast<void*>(&HTexLock), reinterpret_cast<void**>(&g_texLock));
            g_dumpOn = live_config::Get()->GetBool("dev.texture_dump");
            g_fontOn = false;  // Harry Potter: the game's font for the play-area message (later stage)
            Hook((*reinterpret_cast<void***>(tx))[20], reinterpret_cast<void*>(&HTexUnlock), reinterpret_cast<void**>(&g_texUnlock));
            if (g_dumpOn) LOG_I("ex_pools: dev.texture_dump on - textures the game fills are written to lhobvr-texdump\\");
            tx->Release();
        }
    }
    if (g_on)
        LOG_I("ex_pools: on - managed textures/buffers get Ex-device stand-ins%s",
              g_staging ? "; textures are filled in a memory copy and sent on the drawing thread (render.texture_staging)" : "");
    if (g_on) LOG_I("ex_pools: render.buffer_staging %s", g_bufStaging ? "on - managed buffers keep a memory copy for the game's locks" : "off");
    else
        LOG_E("ex_pools: only %d of 5 hooks installed - managed resources will fail on the Ex device", n);
    return g_on;
}

void LogStats() {
    static DWORD last = 0;
    const DWORD now = GetTickCount();
    if (now - last < 10000) return;
    last = now;
    if (g_on)
        LOG_I("ex_pools: %ld managed resources given stand-ins (%ld not lockable), %ld failed; lock failures %ld; locks vb/ib/tex %ld/%ld/%ld, of which read-only %ld/%ld/%ld",
              g_converted, g_unlockable, g_failed, g_lockFails, g_locks[0], g_locks[1], g_locks[2], g_readLocks[0], g_readLocks[1], g_readLocks[2]);
    if (!g_on) return;
    char buf[1024];
    int n = 0;
    for (int k = 0; k < kCost; ++k) {
        const LONG64 c = InterlockedExchange64(&g_costN[k], 0), us = InterlockedExchange64(&g_costUs[k], 0),
                     mx = InterlockedExchange64(&g_costMaxUs[k], 0);
        if (c && n < 900)
            n += sprintf_s(buf + n, sizeof(buf) - n, " %s %lld (%.1f ms, worst %.2f, %ld off the device thread)", kCostName[k], c,
                           us / 1000.0, mx / 1000.0, InterlockedExchange(&g_offThread[k], 0));
    }
    LOG_I("ex_pools: last 10 s cost:%s", n ? buf : " nothing created or locked");
    if (g_bufStaging)
        LOG_I("ex_pools: buffer_staging: %ld buffers with a memory copy (%.1f MB, %ld skipped for address space); last 10 s: %lld read locks and %lld writing locks served from the copy, %.2f MB sent to the graphics card",
              g_shadowCount, g_shadowBytes / 1048576.0, g_shadowSkipped, InterlockedExchange64(&g_shadowReads, 0),
              InterlockedExchange64(&g_shadowWrites, 0), InterlockedExchange64(&g_shadowSentBytes, 0) / 1048576.0);
    if (g_staging) {
        const LONG64 up = InterlockedExchange64(&g_upDone, 0), us = InterlockedExchange64(&g_upUs, 0);
        PROCESS_MEMORY_COUNTERS_EX pm{};
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof(pm));
        MEMORYSTATUSEX ms{sizeof(ms)};
        GlobalMemoryStatusEx(&ms);
        LOG_I("ex_pools: texture_staging: %lld levels sent to the graphics card on the drawing thread (%.1f ms); game memory %llu MB private, address space used %llu of %llu MB",
              up, us / 1000.0, static_cast<unsigned long long>(pm.PrivateUsage >> 20),
              static_cast<unsigned long long>((ms.ullTotalVirtual - ms.ullAvailVirtual) >> 20),
              static_cast<unsigned long long>(ms.ullTotalVirtual >> 20));
    }
}

void LogCallers(const char* what, const void* const* sp) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    char t[900] = {};
    for (int i = 0, n = 0; i < 1200 && n < 24; ++i) {
        uintptr_t v = 0;
        __try {
            v = reinterpret_cast<uintptr_t>(sp[i]);
            if (v < base + 0x1000 || v > base + 0x1200000) continue;
            const unsigned char* c = reinterpret_cast<const unsigned char*>(v);
            if (c[-5] != 0xE8 && c[-2] != 0xFF && c[-3] != 0xFF && c[-6] != 0xFF) continue;  // not after a call
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            break;
        }
        char b[32];
        snprintf(b, sizeof(b), " %X@%X", static_cast<unsigned>(v - base), i * 4);
        strcat_s(t, b), ++n;
    }
    LOG_I("callers: %s:%s", what, t);
}

void OnPresent() {
    if (g_staging) FlushUploads();
}

void TakeFrame(int& creates, double& createMs, double& lockMs) {
    creates = static_cast<int>(InterlockedExchange64(&g_frameCreates, 0));
    createMs = InterlockedExchange64(&g_frameCreateUs, 0) / 1000.0;
    lockMs = InterlockedExchange64(&g_frameLockUs, 0) / 1000.0;
}

}  // namespace lhobvr::ex_pools
