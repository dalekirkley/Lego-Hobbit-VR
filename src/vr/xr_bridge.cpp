#include "vr/xr_bridge.h"
#include "diagnostics/sleep_watch.h"
#include "diagnostics/hitch_probe.h"

#include <vector>
#include <windows.h>

#include <cmath>
#include <d3d9.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/config.h"
#include "core/time_scale.h"
#include "core/entry.h"
#include "core/system_d3d9.h"
#include "diagnostics/log.h"
#include "render/second_eye.h"
#include "render/ex_pools.h"
// fear-vr's shared contract (MIT): identical layout in the 32- and 64-bit builds.
#include "ipc_names.h"
#include "protocol.h"
#include "protocol_utils.h"

namespace lhobvr::xr_bridge {
namespace {

constexpr DWORD kRequestWaitMs = 20;  // longest we hold the game for a new headset frame (fear-vr AD-021)

// ---- shared memory + events ---------------------------------------------------
HANDLE g_mapping = nullptr, g_frameReady = nullptr, g_slotConsumed = nullptr, g_requestEvent = nullptr;
FearVrSharedHeader* g_shared = nullptr;
uint64_t g_session = 0;
HANDLE g_hostProcess = nullptr;
bool g_started = false;
const char* g_status = "off";

// ---- helper D3D9Ex device that owns the shared textures -------------------------
using Direct3DCreate9Ex_t = HRESULT(WINAPI*)(UINT, IDirect3D9Ex**);
IDirect3D9Ex* g_d3dEx = nullptr;
IDirect3DDevice9Ex* g_devEx = nullptr;
HWND g_helperWnd = nullptr;
UINT g_w = 0, g_h = 0;
IDirect3DTexture9* g_tex[FEARVR_EYE_COUNT][FEARVR_SLOTS_PER_EYE] = {};
// Per eye (index 0/1): the game device reads the back buffer into gameSys
// (asynchronously - collected a frame later or after the headset wait), then
// it is copied into exSys on the helper device and uploaded to the slot texture.
IDirect3DSurface9* g_exSys[2] = {};
IDirect3DSurface9* g_gameSys[2] = {};
// Zero-copy variant: a helper-device texture that uses gameSys's own memory
// (D3D9Ex accepts a system-memory pointer as the "shared handle" of a
// SYSTEMMEM texture), so the CPU never copies the image. Null: memcpy path.
IDirect3DTexture9* g_exAlias[2] = {};
IDirect3DQuery9* g_exQuery = nullptr;
IDirect3DQuery9* g_gameQuery = nullptr;  // on the game device: used only to flush queued work to the GPU
// vr.d3d9ex: the game's own device is D3D9Ex, so the slot textures are created
// on it and each eye is copied GPU-to-GPU (StretchRect) - no system memory.
bool g_direct = false;

uint64_t g_generation = 0;

// ---- eye sequencing -------------------------------------------------------------
SRWLOCK g_lock = SRWLOCK_INIT;
enum class Kind { None, Mono, Stereo };
struct FrameJob {
    Kind kind = Kind::None;
    int eye = 0;
    FearVrRenderRequest req{};
    float movie = 0.0f;  // > 0: 3D movie frame (cutscene.screen_3d), the host's crop
    bool pairInOne = false;  // vr.second_eye = from_depth: this picture makes the whole pair
};
std::atomic<float> g_wantMovie{0.0f};
float g_frameShape = 0.0f, g_slotShape[FEARVR_SLOTS_PER_EYE] = {};  // SetFrameShape, for the picture under way and per slot
float g_slotMovie[FEARVR_SLOTS_PER_EYE] = {};  // set before the pair's last eye is queued
FrameJob g_job;            // what the frame being drawn right now was set up for
EyeTarget g_next;          // published to the camera code for the next frame
int g_pairSlot = -1;       // slot index holding the left eye while the right is drawn
int g_pairFirst = 0;       // eye drawn first in the current pair (vr.right_eye_first, BUG-019 test)
uint64_t g_lastDone = 0;   // newest request id already handed to the host
std::atomic<bool> g_wantStereo{false};
std::atomic<bool> g_cinemaPlay{false};  // SetCinemaPlay

// stats
uint64_t g_pairs = 0, g_monoFrames = 0, g_dropped = 0, g_waitTimeouts = 0, g_staleWakes = 0, g_noTarget = 0;
double g_copyMsSum = 0, g_copyMsMax = 0, g_partMs[4] = {};
double g_gameMs = 0, g_waitMs = 0, g_bridgeMs = 0;  // per 10 s window: outside OnPresent, waiting for the headset, inside
uint64_t g_presents = 0;
double g_split[3] = {};  // per copy: GPU still drawing, readback copy, upload+publish (BUG-001)
uint64_t g_splitN = 0, g_splitPub = 0;
bool g_bench = false;
double g_benchMs = 0;
uint64_t g_benchN = 0;    // dev.bridge_bench: run the copy path every frame without a headset
bool g_useWorkerFlag();
LARGE_INTEGER g_leaveTick{};
// Missed headset frames (stutter): per pair, how long each eye took in the
// game (game work + the previous Present) and how long we waited for the
// headset's request. Logged when a request skips headset frames.
double g_lastGameMs = 0.0, g_lastWaitOne = 0.0, g_eyeGame[2] = {}, g_pairWait = 0.0;
int g_lastCreates = 0, g_eyeCreates[2] = {};
double g_lastCreateMs = 0.0, g_lastLockMs = 0.0, g_eyeCreateMs[2] = {}, g_eyeLockMs[2] = {};
double g_eyeParts[2][3] = {}, g_lastSlept = 0.0, g_eyeSlept[2] = {};
uint64_t g_skipEvents = 0, g_skipFrames = 0, g_pairsSeen = 0;
unsigned g_skipLogged = 0;
DWORD g_skipLogTick = 0;
double QpcMs(const LARGE_INTEGER& a, const LARGE_INTEGER& b) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return 1000.0 * static_cast<double>(b.QuadPart - a.QuadPart) / static_cast<double>(f.QuadPart);
}
uint64_t g_copySamples = 0;

volatile LONG* AtomicState(FearVrSlot& s) { return reinterpret_cast<volatile LONG*>(&s.state); }

// dev.fake_headset (developer tests only, BUG-010): the headset asleep on the
// desk asks for no pictures, so the game would never draw in 3D. This makes up
// the headset's requests instead: 72 per second, head still at 1 m height.
bool FakeHeadset() {
    static const bool on = live_config::Get()->GetBool("dev.fake_headset");
    return on;
}
double FakeHz() {
    static const double hz = live_config::Get()->GetInt("dev.fake_refresh_hz");
    return hz;
}
uint64_t FakeTick() {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    // dev.fake_request_late_ms: each made-up headset frame becomes visible 50-100% of
    // this long after its moment, like the real headset program's late requests
    // whole numbers: with Direct3D 9's low-precision mode a double of this size was
    // rounded to several headset frames on a PC that had been on for days
    const uint64_t t = static_cast<uint64_t>(time_scale::RealQpc()) * static_cast<uint64_t>(FakeHz());
    const uint64_t freq = static_cast<uint64_t>(f.QuadPart);
    uint64_t tick = t / freq;
    const double late = live_config::Get()->GetFloat("dev.fake_request_late_ms") * FakeHz() / 1000.0;
    if (late > 0.0) {
        const uint64_t h = (tick * 2246822519ULL) >> 7;
        const double need = late * (0.5 + 0.5 * static_cast<double>(h % 1000) / 1000.0);
        if (static_cast<double>(t % freq) / static_cast<double>(freq) < need) --tick;
    }
    // dev.fake_pulse: half a second of two refreshes per picture, half a second of three
    if (live_config::Get()->GetBool("dev.fake_pulse")) tick -= tick % (t / freq * 2 / static_cast<uint64_t>(FakeHz()) % 2 ? 3 : 2);
    return tick + 1;
}
void FakeRequest(FearVrRenderRequest& out) {
    out = {};
    out.frameId = FakeTick();
    out.predictedDisplayTimeNs = out.frameId * 1000000000ULL / static_cast<uint64_t>(FakeHz());  // vr.headset_clock
    {   // dev.fake_display_jitter_ms: wobble like the real headset's predictions
        const float j = static_cast<float>(live_config::Get()->GetFloat("dev.fake_display_jitter_ms"));
        if (j > 0.0f) {
            const uint64_t h = out.frameId * 2654435761ULL;
            const double r = static_cast<double>((h >> 8) % 2001) / 1000.0 - 1.0;  // -1..1
            out.predictedDisplayTimeNs += static_cast<int64_t>(r * j * 1e6);
        }
    }
    // dev.fake_head_x: move the pretend head sideways (metres), live
    float hx = static_cast<float>(live_config::Get()->GetFloat("dev.fake_head_x"));
    // dev.fake_head_sway / _sway_yaw: a head that never stands still, one swing in 2 s (BUG-027)
    LARGE_INTEGER sf;
    QueryPerformanceFrequency(&sf);
    const float swing = static_cast<float>(std::sin(3.14159265 * static_cast<double>(time_scale::RealQpc()) / static_cast<double>(sf.QuadPart)));
    hx += swing * static_cast<float>(live_config::Get()->GetFloat("dev.fake_head_sway"));
    // dev.fake_head_yaw / _pitch: turn the pretend head (degrees, live; positive = left / up)
    const float yaw = (static_cast<float>(live_config::Get()->GetFloat("dev.fake_head_yaw")) +
                       swing * static_cast<float>(live_config::Get()->GetFloat("dev.fake_head_sway_yaw"))) * 0.0174533f;
    const float pitch = static_cast<float>(live_config::Get()->GetFloat("dev.fake_head_pitch")) * 0.0174533f;
    const float roll = static_cast<float>(live_config::Get()->GetFloat("dev.fake_head_roll")) * 0.0174533f;
    const float cy = std::cos(yaw * 0.5f), sy = std::sin(yaw * 0.5f), cp = std::cos(pitch * 0.5f), sp = std::sin(pitch * 0.5f);
    for (int e = 0; e < 2; ++e) {
        FearVrEyeView& v = out.eye[e];
        const float ex = e == 0 ? -0.032f : 0.032f;
        v.pose.px = ex * std::cos(yaw) + hx;
        v.pose.pz = -ex * std::sin(yaw);
        v.pose.py = 1.0f;
        // yaw about Y, then pitch about the head's X: q = qYaw * qPitch
        v.pose.qw = cy * cp;
        v.pose.qx = cy * sp;
        v.pose.qy = sy * cp;
        v.pose.qz = -sy * sp;
        if (roll != 0.0f) {  // dev.fake_head_roll: then tilt about the look direction, q = q * qRoll
            const float c = std::cos(roll * 0.5f), s = std::sin(roll * 0.5f);
            const float x = v.pose.qx, y = v.pose.qy, z = v.pose.qz, w = v.pose.qw;
            v.pose.qx = x * c + y * s, v.pose.qy = y * c - x * s, v.pose.qz = z * c + w * s, v.pose.qw = w * c - z * s;
        }
        v.fov.angleLeft = -0.9f, v.fov.angleRight = 0.9f, v.fov.angleUp = 0.9f, v.fov.angleDown = -0.9f;
    }
    out.flags = FEARVR_RF_VALID | static_cast<uint32_t>(FakeHz()) << 24;
}

bool ReadRequest(FearVrRenderRequest& out) {
    if (!g_shared) return false;
    if (FakeHeadset()) {
        FakeRequest(out);
        return true;
    }
    for (int tries = 0; tries < 8; ++tries) {
        const uint64_t a = *reinterpret_cast<volatile uint64_t*>(&g_shared->requestSequence);
        if (a & 1ULL) {
            YieldProcessor();
            continue;
        }
        MemoryBarrier();
        out = g_shared->request;
        MemoryBarrier();
        const uint64_t b = *reinterpret_cast<volatile uint64_t*>(&g_shared->requestSequence);
        if (a == b) return (out.flags & FEARVR_RF_VALID) != 0 && out.frameId != 0;
    }
    return false;
}

bool FakeHeadset();
// dev.fake_headset also stands in for the host (headset off: SteamVR cannot start one)
bool HostReady() { return g_shared && ((g_shared->bridgeFlags & FEARVR_BF_HOST_READY) != 0 || FakeHeadset()); }

void SetFlag(uint32_t flag, bool on) {
    if (!g_shared) return;
    if (on)
        InterlockedOr(reinterpret_cast<volatile LONG*>(&g_shared->bridgeFlags), static_cast<LONG>(flag));
    else
        InterlockedAnd(reinterpret_cast<volatile LONG*>(&g_shared->bridgeFlags), ~static_cast<LONG>(flag));
}

// ---- start-up -------------------------------------------------------------------
bool CreateIpc() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    g_session = (static_cast<uint64_t>(GetCurrentProcessId()) << 32) ^ static_cast<uint64_t>(t.QuadPart) ^ 0x4C48505652ULL;
    if (g_session == 0) g_session = 1;
    const std::wstring map = fearvr::MakeIpcObjectName(g_session, L"Mapping");
    g_mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(FearVrSharedHeader), map.c_str());
    if (!g_mapping) return false;
    g_shared = static_cast<FearVrSharedHeader*>(MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(FearVrSharedHeader)));
    if (!g_shared) return false;
    fearvr::InitializeProtocolHeader(*g_shared);
    g_shared->gameProcessId = GetCurrentProcessId();
    g_frameReady = CreateEventW(nullptr, FALSE, FALSE, fearvr::MakeIpcObjectName(g_session, L"FrameReady").c_str());
    g_slotConsumed = CreateEventW(nullptr, FALSE, FALSE, fearvr::MakeIpcObjectName(g_session, L"SlotConsumed").c_str());
    g_requestEvent = CreateEventW(nullptr, FALSE, FALSE, fearvr::MakeIpcObjectName(g_session, L"RenderRequest").c_str());
    return g_frameReady && g_slotConsumed && g_requestEvent;
}

bool CreateHelperDevice() {
    auto create = reinterpret_cast<Direct3DCreate9Ex_t>(SystemD3D9Proc("Direct3DCreate9Ex"));
    if (!create || FAILED(create(D3D_SDK_VERSION, &g_d3dEx))) return false;
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"LhpVrBridgeHelper";
    RegisterClassW(&wc);
    g_helperWnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferWidth = pp.BackBufferHeight = 1;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.hDeviceWindow = g_helperWnd;
    // FPU_PRESERVE: never change the game thread's floating-point mode.
    const DWORD flags = D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED | D3DCREATE_FPU_PRESERVE;
    if (FAILED(g_d3dEx->CreateDeviceEx(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, g_helperWnd, flags, &pp, nullptr, &g_devEx)))
        return false;
    LUID luid{};
    g_d3dEx->GetAdapterLUID(D3DADAPTER_DEFAULT, &luid);
    g_shared->gameAdapterLuid = fearvr::PackLuid(static_cast<uint32_t>(luid.HighPart), luid.LowPart);
    g_devEx->CreateQuery(D3DQUERYTYPE_EVENT, &g_exQuery);
    LOG_I("xr_bridge: helper D3D9Ex device ready, adapter luid=0x%lX:%lX", luid.HighPart, luid.LowPart);
    return true;
}

bool LaunchHost() {
    const std::wstring dir = entry::ModDir();
    const std::wstring exe = dir + L"\\lhobvr-host.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        LOG_W("xr_bridge: %ls not found - headset off, flat screen only", exe.c_str());
        return false;
    }
    DeleteFileW((dir + L"\\lhobvr-eyestep.txt").c_str());  // BUG-019 test: sent again at the first 3D frame
    DeleteFileW((dir + L"\\lhobvr-ss.txt").c_str());  // a live value from last time; the start value goes on the command line
    const std::wstring logs = dir + L"\\lhobvr-logs";
    CreateDirectoryW(logs.c_str(), nullptr);
    wchar_t cmd[1024];
    const double ss = live_config::Get()->GetFloat("vr.supersampling");
    // vr.request_after_submit (BUG-015): the headset program starts the game's next
    // picture only after handing its own GPU work over, so the two don't collide
    const bool late = live_config::Get()->GetBool("vr.request_after_submit");
    // vr.pair_wait_ms (BUG-015): the headset program waits this long for a pair
    // that is a moment late, instead of showing the previous pair again
    const int pairWaitUs = static_cast<int>(live_config::Get()->GetFloat("vr.pair_wait_ms") * 1000.0 + 0.5);
    // vr.steamvr_fills_in (standalone Steam Frame): send only new pairs, so SteamVR
    // sees the real speed and its motion smoothing can make the pictures between.
    // vr.recover_reserve looks for a frame loop that waits too long: off with it.
    const bool fillIn = live_config::Get()->GetBool("vr.steamvr_fills_in");
    swprintf(cmd, 1024, L"\"%ls\" --ipc-session %llu --exit-on-game-disconnect --supersampling %.2f --max-fps %d%ls%ls%ls%ls%ls%ls%ls%ls%ls%ls%ls --pair-wait-us %d --log-dir \"%ls\"",
             exe.c_str(), static_cast<unsigned long long>(g_session), ss, live_config::Get()->GetInt("vr.max_fps"), live_config::Get()->GetBool("vr.steady_fps") ? L" --steady-pace" : L"",
             live_config::Get()->GetBool("vr.pair_reserve") ? L" --pair-reserve" : L"", late ? L" --request-after-submit" : L"",
             fillIn ? L" --new-pairs-only" : L"",
             live_config::Get()->GetBool("vr.side_events") ? L" --side-events" : L"",
             live_config::Get()->GetBool("vr.protect_host") ? L" --protect-frame-loop" : L"",
             live_config::Get()->GetBool("vr.drop_old_pairs") ? L" --drop-old-pairs" : L"",
             live_config::Get()->GetBool("vr.recover_reserve") && !fillIn ? L" --recover-reserve" : L"",
             live_config::Get()->GetBool("dev.reserve_test") ? L" --reserve-test" : L"",
             live_config::Get()->GetBool("vr.fine_timer") ? L" --fine-timer" : L"",
             live_config::Get()->GetBool("vr.loss_trace") ? L" --loss-trace" : L"", pairWaitUs, logs.c_str());
    // vr.own_steamvr_identity: without the game's Steam app id in its
    // environment, SteamVR files the headset program under its own entry
    // (named by its OpenXR application name, "LEGO The Hobbit") instead of the
    // game's Steam app (285160); in Harry Potter SteamVR had cached that entry's
    // name as F.E.A.R. VR.
    std::vector<wchar_t> env;
    if (live_config::Get()->GetBool("vr.own_steamvr_identity")) {
        if (wchar_t* block = GetEnvironmentStringsW()) {
            for (const wchar_t* e = block; *e; e += wcslen(e) + 1) {
                if (_wcsnicmp(e, L"SteamAppId=", 11) == 0 || _wcsnicmp(e, L"SteamGameId=", 12) == 0 ||
                    _wcsnicmp(e, L"SteamOverlayGameId=", 19) == 0)
                    continue;
                env.insert(env.end(), e, e + wcslen(e) + 1);
            }
            FreeEnvironmentStringsW(block);
        }
        env.push_back(L'\0');
        if (env.size() == 1) env.push_back(L'\0');
    }
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW | (env.empty() ? 0 : CREATE_UNICODE_ENVIRONMENT),
                        env.empty() ? nullptr : env.data(), dir.c_str(), &si, &pi)) {
        LOG_E("xr_bridge: could not start the headset host (error %lu)", GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    g_hostProcess = pi.hProcess;
    LOG_I("xr_bridge: headset host started (pid %lu, session %016llX)", pi.dwProcessId,
          static_cast<unsigned long long>(g_session));
    return true;
}

void Drain();  // copy worker, below
bool PublishLate(bool wait);  // vr.publish_when_ready, below

// ---- shared textures --------------------------------------------------------------
void ReleaseTextures() {
    for (auto& eye : g_tex)
        for (auto*& t : eye)
            if (t) {
                t->Release();
                t = nullptr;
            }
    for (auto*& s : g_exSys)
        if (s) s->Release(), s = nullptr;
    for (auto*& a : g_exAlias)
        if (a) a->Release(), a = nullptr;
    for (auto*& s : g_gameSys)
        if (s) s->Release(), s = nullptr;
    if (g_shared)
        for (auto& eye : g_shared->slot)
            for (auto& s : eye) {
                InterlockedExchange(AtomicState(s), FEARVR_SLOT_EMPTY);
                s.sharedHandle = 0;
            }
    g_w = g_h = 0;
    g_pairSlot = -1;
}

bool EnsureTextures(IDirect3DDevice9* game, UINT w, UINT h, D3DFORMAT backFmt) {
    if (g_direct) {
        if (g_w == w && g_h == h && g_tex[0][0]) return true;
        Drain();
        PublishLate(true);
        ReleaseTextures();
        for (uint32_t e = 0; e < FEARVR_EYE_COUNT; ++e)
            for (uint32_t i = 0; i < FEARVR_SLOTS_PER_EYE; ++i) {
                HANDLE shared = nullptr;
                const HRESULT hr = game->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                                       &g_tex[e][i], &shared);
                if (FAILED(hr) || !shared) {
                    LOG_E("xr_bridge: shared eye texture on the game device failed (0x%08lX)", hr);
                    return false;
                }
                FearVrSlot& sl = g_shared->slot[e][i];
                sl.sharedHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(shared));
                sl.width = w;
                sl.height = h;
                sl.format = FEARVR_FMT_B8G8R8A8;
                sl.frameId = 0;
                sl.generation = 0;
                InterlockedExchange(AtomicState(sl), FEARVR_SLOT_EMPTY);
            }
        g_w = w;
        g_h = h;
        LOG_I("xr_bridge: copy path direct (D3D9Ex game device, GPU only); eye images %ux%u, 3 slots per eye", w, h);
        return true;
    }
    if (g_w == w && g_h == h && g_gameSys[0] && g_gameSys[1]) return true;
    Drain();
    ReleaseTextures();
    for (int b = 0; b < 2; ++b) {
        if (FAILED(game->CreateOffscreenPlainSurface(w, h, backFmt, D3DPOOL_SYSTEMMEM, &g_gameSys[b], nullptr)))
            return false;
        if (FAILED(g_devEx->CreateOffscreenPlainSurface(w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &g_exSys[b], nullptr)))
            return false;
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(g_gameSys[b]->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            void* bits = lr.pBits;
            const bool tight = lr.Pitch == static_cast<INT>(w * 4);
            g_gameSys[b]->UnlockRect();
            HANDLE mem = bits;
            if (!tight || FAILED(g_devEx->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &g_exAlias[b], &mem)))
                g_exAlias[b] = nullptr;
        }
    }
    LOG_I("xr_bridge: copy path %s", g_exAlias[0] && g_exAlias[1] ? "zero-copy (shared system memory)" : "memcpy");
    for (uint32_t e = 0; e < FEARVR_EYE_COUNT; ++e)
        for (uint32_t i = 0; i < FEARVR_SLOTS_PER_EYE; ++i) {
            HANDLE shared = nullptr;
            if (FAILED(g_devEx->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                              &g_tex[e][i], &shared)))
                return false;
            FearVrSlot& s = g_shared->slot[e][i];
            s.sharedHandle = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(shared));
            s.width = w;
            s.height = h;
            s.format = FEARVR_FMT_B8G8R8A8;
            s.frameId = 0;
            s.generation = 0;
            InterlockedExchange(AtomicState(s), FEARVR_SLOT_EMPTY);
        }
    g_w = w;
    g_h = h;
    LOG_I("xr_bridge: eye images %ux%u (game back buffer), 3 slots per eye", w, h);
    return true;
}

// A slot index free in both eyes (EMPTY, or READY but never picked up). -1: none.
int ClaimSlot() {
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < static_cast<int>(FEARVR_SLOTS_PER_EYE); ++i) {
            if (i == g_pairSlot) continue;
            const LONG from = pass == 0 ? FEARVR_SLOT_EMPTY : FEARVR_SLOT_READY;
            FearVrSlot& l = g_shared->slot[0][i];
            FearVrSlot& r = g_shared->slot[1][i];
            if (InterlockedCompareExchange(AtomicState(l), FEARVR_SLOT_WRITING, from) != from) continue;
            if (InterlockedCompareExchange(AtomicState(r), FEARVR_SLOT_WRITING, from) != from) {
                InterlockedExchange(AtomicState(l), from);
                continue;
            }
            return i;
        }
    return -1;
}

void ReleaseSlot(int i) {
    if (i < 0) return;
    InterlockedExchange(AtomicState(g_shared->slot[0][i]), FEARVR_SLOT_EMPTY);
    InterlockedExchange(AtomicState(g_shared->slot[1][i]), FEARVR_SLOT_EMPTY);
}

// Step 1 (cheap): queue a GPU->system-memory copy of the back buffer into buffer `b`.
bool IssueReadback(IDirect3DDevice9* game, int b) {
    IDirect3DSurface9* back = nullptr;
    if (FAILED(game->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back))) return false;
    D3DSURFACE_DESC d{};
    back->GetDesc(&d);
    bool ok = d.MultiSampleType == D3DMULTISAMPLE_NONE && EnsureTextures(game, d.Width, d.Height, d.Format);
    if (ok) {
        // Timing split (BUG-001): first wait until the GPU has finished drawing
        // this frame, then time the copy itself. GetRenderTargetData would wait
        // for the GPU anyway; doing it explicitly tells the two costs apart.
        LARGE_INTEGER a, m, z;
        QueryPerformanceCounter(&a);
        if (!g_useWorkerFlag() && (g_gameQuery || SUCCEEDED(game->CreateQuery(D3DQUERYTYPE_EVENT, &g_gameQuery)))) {
            g_gameQuery->Issue(D3DISSUE_END);
            while (g_gameQuery->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) YieldProcessor();
        }
        QueryPerformanceCounter(&m);
        ok = SUCCEEDED(game->GetRenderTargetData(back, g_gameSys[b]));
        QueryPerformanceCounter(&z);
        g_split[0] += QpcMs(a, m);
        g_split[1] += QpcMs(m, z);
        ++g_splitN;
    }
    back->Release();
    // Drivers may hold the copy until we lock the surface; flushing starts it now,
    // so it runs while the game draws the next frame.
    if (ok && (g_gameQuery || SUCCEEDED(game->CreateQuery(D3DQUERYTYPE_EVENT, &g_gameQuery)))) {
        g_gameQuery->Issue(D3DISSUE_END);
        g_gameQuery->GetData(nullptr, 0, D3DGETDATA_FLUSH);
    }
    return ok;
}

// Step 2a (game thread): wait until the copy into system memory has finished
// (memcpy path: also copy it into the helper device's buffer).
bool CollectReadback(int b) {
    if (!g_gameSys[b] || !g_exSys[b]) return false;
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    D3DLOCKED_RECT src{}, dst{};
    if (FAILED(g_gameSys[b]->LockRect(&src, nullptr, D3DLOCK_READONLY))) return false;  // waits for the GPU copy
    if (g_exAlias[b]) {
        g_gameSys[b]->UnlockRect();
    } else {
        if (FAILED(g_exSys[b]->LockRect(&dst, nullptr, 0))) {
            g_gameSys[b]->UnlockRect();
            return false;
        }
        const size_t rowBytes = static_cast<size_t>(g_w) * 4;
        const auto* s = static_cast<const unsigned char*>(src.pBits);
        auto* o = static_cast<unsigned char*>(dst.pBits);
        if (src.Pitch == dst.Pitch && static_cast<size_t>(src.Pitch) == rowBytes)
            memcpy(o, s, rowBytes * g_h);
        else
            for (UINT y = 0; y < g_h; ++y)
                memcpy(o + static_cast<size_t>(y) * dst.Pitch, s + static_cast<size_t>(y) * src.Pitch, rowBytes);
        g_exSys[b]->UnlockRect();
        g_gameSys[b]->UnlockRect();
    }
    QueryPerformanceCounter(&t1);
    const double ms = QpcMs(t0, t1);
    g_partMs[1] += ms;  // wait for GPU + memcpy
    g_copyMsSum += ms;
    return true;
}

// Step 2b (any thread - helper device only): upload buffer `b` into `slot` for
// one eye, or both eyes for the flat screen.
bool UploadReadback(int b, int slot, bool bothEyes, int eye) {
    if (slot < 0 || !g_exSys[b]) return false;
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    IDirect3DSurface9* from = g_exSys[b];
    if (g_exAlias[b]) {
        from = nullptr;
        g_exAlias[b]->GetSurfaceLevel(0, &from);
    }
    bool ok = from != nullptr;
    for (int e = 0; e < FEARVR_EYE_COUNT && ok; ++e) {
        if (!bothEyes && e != eye) continue;
        IDirect3DSurface9* level = nullptr;
        if (FAILED(g_tex[e][slot]->GetSurfaceLevel(0, &level))) {
            ok = false;
            break;
        }
        ok = SUCCEEDED(g_devEx->UpdateSurface(from, nullptr, level, nullptr));
        level->Release();
    }
    if (g_exAlias[b] && from) from->Release();
    QueryPerformanceCounter(&t1);
    const double ms = QpcMs(t0, t1);
    g_partMs[2] += ms;  // upload
    g_copyMsSum += ms;
    if (ms > g_copyMsMax) g_copyMsMax = ms;
    ++g_copySamples;
    return ok;
}

bool FinishReadback(int b, int slot, bool bothEyes, int eye) {
    return slot >= 0 && CollectReadback(b) && UploadReadback(b, slot, bothEyes, eye);
}

FearVrGameCameraSample g_fade[FEARVR_EYE_COUNT] = {};  // play.outside_view_fade, per eye (host patch 0003)
SRWLOCK g_fadeLock = SRWLOCK_INIT;

// `fade`: the view edges that belong to this pair (null: the newest ones)
void MarkReady(int i, uint64_t frameId, const FearVrGameCameraSample* fade = nullptr) {
    ++g_generation;
    AcquireSRWLockShared(&g_fadeLock);
    for (int e = 0; e < FEARVR_EYE_COUNT; ++e) {
        FearVrSlot& s = g_shared->slot[e][i];
        s.frameId = frameId;
        s.generation = g_generation;
        s.camera = fade ? fade[e] : g_fade[e];  // flags 0 = no fade (host ignores it)
        if (g_slotMovie[i] > 0.0f) {  // 3D movie frame (host patch 0012)
            s.camera = {};
            s.camera.flags = FEARVR_GCF_LHPVR_MOVIE;
            s.camera.pose.px = g_slotMovie[i];
        }
        if (g_slotShape[i] > 0.0f) {  // host patch 0030
            if (g_slotMovie[i] <= 0.0f) s.camera = {};
            s.camera.pose.py = g_slotShape[i];
        }
    }
    static float s_shape = 0.0f;
    if (g_slotShape[i] != s_shape) s_shape = g_slotShape[i], LOG_I("xr_bridge: pictures to be shown at height/width %.4f (0 = their own)", s_shape);
    ReleaseSRWLockShared(&g_fadeLock);
    MemoryBarrier();
    InterlockedExchange(AtomicState(g_shared->slot[0][i]), FEARVR_SLOT_READY);
    InterlockedExchange(AtomicState(g_shared->slot[1][i]), FEARVR_SLOT_READY);
    SetEvent(g_frameReady);
}

// ---- copy worker (fear-vr AD-006 pattern) ----------------------------------------------
// The game thread only queues the GPU->memory copy (GetRenderTargetData) and
// hands a job to this thread, which waits for it, uploads it to the helper
// device and marks the pair READY - while the game draws the next eye. Needs
// the game device created with D3DCREATE_MULTITHREADED (see d3d9_hooks).
struct CopyJob {
    int buf = 0, slot = -1, eye = 0;
    bool both = false, publish = false;
    bool uploadOnly = false;  // vr.upload_worker: the game thread already collected the copy
    uint64_t frameId = 0;
};
CRITICAL_SECTION g_qLock;
CopyJob g_q[8];
int g_qHead = 0, g_qCount = 0;
HANDLE g_qEvent = nullptr, g_idleEvent = nullptr, g_bufFree[2] = {};
bool g_slotFailed[FEARVR_SLOTS_PER_EYE] = {};
bool g_workerBusy = false;
bool g_useWorker = false;  // vr.copy_worker (needs the multithreaded game device)
bool g_uploadWorker = false;  // vr.upload_worker: upload + publish on the worker (helper device only)
bool g_useWorkerFlag() { return g_useWorker; }

DWORD WINAPI CopyWorker(void*) {
    for (;;) {
        WaitForSingleObject(g_qEvent, INFINITE);
        for (;;) {
            EnterCriticalSection(&g_qLock);
            if (g_qCount == 0) {
                g_workerBusy = false;
                SetEvent(g_idleEvent);
                LeaveCriticalSection(&g_qLock);
                break;
            }
            const CopyJob job = g_q[g_qHead];
            g_qHead = (g_qHead + 1) % 8;
            --g_qCount;
            LeaveCriticalSection(&g_qLock);

            LARGE_INTEGER r0, r1;
            QueryPerformanceCounter(&r0);
            const bool ok = job.uploadOnly ? UploadReadback(job.buf, job.slot, job.both, job.eye)
                                           : FinishReadback(job.buf, job.slot, job.both, job.eye);
            QueryPerformanceCounter(&r1);
            LARGE_INTEGER p0, p1;
            QueryPerformanceCounter(&p0);
            if (job.uploadOnly && g_exQuery) {
                // the GPU reads the buffer during the upload: wait before the game reuses it
                g_exQuery->Issue(D3DISSUE_END);
                while (g_exQuery->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) Sleep(0);
            }
            QueryPerformanceCounter(&p1);
            SetEvent(g_bufFree[job.buf]);
            if (!ok) g_slotFailed[job.slot] = true;
            if (!job.publish) continue;
            if (g_slotFailed[job.slot]) {
                g_slotFailed[job.slot] = false;
                ReleaseSlot(job.slot);
                ++g_dropped;
                continue;
            }
            if (!job.uploadOnly) {
                QueryPerformanceCounter(&p0);
                if (g_exQuery) {
                    g_exQuery->Issue(D3DISSUE_END);
                    while (g_exQuery->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) Sleep(0);
                }
                QueryPerformanceCounter(&p1);
            }
            {   // diagnostics.handoff_spikes (BUG-015): when did the hand-off wait, and how long
                static DWORD minute = 0;
                static int logged = 0;
                const double rd = QpcMs(r0, r1), gw = QpcMs(p0, p1);
                if ((rd > 8.0 || gw > 8.0) && live_config::Get()->GetBool("diagnostics.handoff_spikes")) {
                    const DWORD t = GetTickCount();
                    if (t - minute > 60000) minute = t, logged = 0;
                    if (logged++ < 120)
                        LOG_I("handoff: spike - picture %s %.1f ms, waiting for the GPU %.1f ms (frame %llu, %s)",
                              job.uploadOnly ? "upload" : "readback", rd, gw, static_cast<unsigned long long>(job.frameId),
                              job.both ? "flat" : "3D");
                }
            }
            g_partMs[3] += QpcMs(p0, p1) * 2.0;
            g_split[2] += QpcMs(p0, p1);
            ++g_splitPub;
            MarkReady(job.slot, job.frameId);
            if (job.both) ++g_monoFrames; else ++g_pairs;
        }
    }
}

bool StartWorker() {
    InitializeCriticalSection(&g_qLock);
    g_useWorker = live_config::Get()->GetBool("vr.copy_worker");
    g_bench = live_config::Get()->GetBool("dev.bridge_bench");
    g_uploadWorker = live_config::Get()->GetBool("vr.upload_worker");
    LOG_I("xr_bridge: picture upload on %s", g_useWorker ? "the copy worker (vr.copy_worker)"
                                             : g_uploadWorker ? "a helper thread (vr.upload_worker)" : "the game thread");
    g_qEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_idleEvent = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    for (auto& e : g_bufFree) e = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    HANDLE th = CreateThread(nullptr, 0, CopyWorker, nullptr, 0, nullptr);
    if (!th) return false;
    SetThreadPriority(th, THREAD_PRIORITY_ABOVE_NORMAL);
    CloseHandle(th);
    return true;
}

// Wait until the worker has finished every queued job (before resizing/Reset).
void Drain() {
    if (g_idleEvent) WaitForSingleObject(g_idleEvent, 500);
}

// Game thread: queue the readback of the current back buffer into buffer `buf`
// and give the worker the job. False: nothing was queued.
bool QueueJob(int buf, int slot, int eye, bool both, bool publish, uint64_t frameId, bool uploadOnly) {
    EnterCriticalSection(&g_qLock);
    if (g_qCount == 8) {
        LeaveCriticalSection(&g_qLock);
        return false;
    }
    ResetEvent(g_bufFree[buf]);
    CopyJob& j = g_q[(g_qHead + g_qCount) % 8];
    j.buf = buf, j.slot = slot, j.eye = eye, j.both = both, j.publish = publish, j.frameId = frameId;
    j.uploadOnly = uploadOnly;
    ++g_qCount;
    g_workerBusy = true;
    ResetEvent(g_idleEvent);
    LeaveCriticalSection(&g_qLock);
    SetEvent(g_qEvent);
    return true;
}

// vr.publish_when_ready (standalone Steam Frame, docs/STANDALONE_FRAME.md): a
// finished pair waits here until the GPU has drawn it, while the game already
// draws the next picture. Before, the game stood still for that (8 ms a pair
// on the headset's own chip). At most one pair waits; device thread only.
struct LatePair {
    bool on = false;
    bool mono = false;
    int slot = 0;
    uint64_t frameId = 0;
    FearVrGameCameraSample fade[FEARVR_EYE_COUNT] = {};  // as it was when the pair was drawn
    IDirect3DQuery9* query = nullptr;
} g_late;

// True when nothing waits any more. `wait`: stand still until the GPU is done.
bool PublishLate(bool wait) {
    if (!g_late.on) return true;
    HRESULT hr;
    while ((hr = g_late.query->GetData(nullptr, 0, D3DGETDATA_FLUSH)) == S_FALSE) {
        if (!wait) return false;
        YieldProcessor();
    }
    g_late.on = false;
    if (FAILED(hr)) {  // device trouble: never show a picture that may be half drawn
        ReleaseSlot(g_late.slot);
        ++g_dropped;
        return true;
    }
    MarkReady(g_late.slot, g_late.frameId, g_late.fade);
    if (g_late.mono) ++g_monoFrames; else ++g_pairs;
    return true;
}

// vr.d3d9ex: copy the back buffer into the slot texture(s) on the GPU; when
// publishing, wait until the GPU has done it (and the frame before it), then
// hand the pair to the host.
bool DirectCapture(IDirect3DDevice9* game, int slot, int eye, bool both, bool publish, uint64_t frameId, bool pairInOne = false) {
    IDirect3DSurface9* back = nullptr;
    if (FAILED(game->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back))) return false;
    D3DSURFACE_DESC d{};
    back->GetDesc(&d);
    LARGE_INTEGER a, m, z;
    QueryPerformanceCounter(&a);
    bool ok = EnsureTextures(game, d.Width, d.Height, d.Format);
    for (int e = 0; e < FEARVR_EYE_COUNT && ok; ++e) {
        if (!both && e != eye) continue;
        IDirect3DSurface9* level = nullptr;
        ok = SUCCEEDED(g_tex[e][slot]->GetSurfaceLevel(0, &level)) &&
             SUCCEEDED(game->StretchRect(back, nullptr, level, nullptr, D3DTEXF_NONE));
        // dev.frame_stamp (BUG-019): the top-left pixel carries the pair's frame
        // number; the headset program (patch 0010) checks each eye shows its own pair
        static const bool stamp = live_config::Get()->GetBool("dev.frame_stamp");
        if (ok && stamp && !both) {
            const RECT px{0, 0, 1, 1};
            game->ColorFill(level, &px, 0xA5000000u | static_cast<D3DCOLOR>(frameId & 0xFFFFFF));
        }
        if (level) level->Release();
    }
    if (ok && pairInOne) {
        IDirect3DTexture9 *drawn = g_tex[eye][slot], *made = g_tex[1 - eye][slot];
        if (!second_eye::Make(game, drawn, made)) {  // no depth in this picture: the same one for both eyes
            IDirect3DSurface9* level = nullptr;
            ok = SUCCEEDED(made->GetSurfaceLevel(0, &level)) && SUCCEEDED(game->StretchRect(back, nullptr, level, nullptr, D3DTEXF_NONE));
            if (level) level->Release();
        }
    }
    static const bool shots = live_config::Get()->GetBool("diagnostics.recon");
    if (ok && shots && publish && !both) second_eye::Shot(game, g_tex[0][slot], g_tex[1][slot]);
    back->Release();
    QueryPerformanceCounter(&m);
    g_split[1] += QpcMs(a, m);
    ++g_splitN;
    if (!ok) {
        if (!publish) g_slotFailed[slot] = true;
        return false;
    }
    if (!publish) return true;
    if (g_slotFailed[slot]) {
        g_slotFailed[slot] = false;
        return false;
    }
    if (live_config::Get()->GetBool("vr.publish_when_ready")) {
        PublishLate(true);  // only one pair may wait
        if (g_late.query || SUCCEEDED(game->CreateQuery(D3DQUERYTYPE_EVENT, &g_late.query))) {
            g_late.query->Issue(D3DISSUE_END);
            g_late.on = true;
            g_late.mono = both;
            g_late.slot = slot;
            g_late.frameId = frameId;
            AcquireSRWLockShared(&g_fadeLock);
            for (int e = 0; e < FEARVR_EYE_COUNT; ++e) g_late.fade[e] = g_fade[e];
            ReleaseSRWLockShared(&g_fadeLock);
            PublishLate(false);
            QueryPerformanceCounter(&z);
            g_split[2] += QpcMs(m, z);
            ++g_splitPub;
            return true;
        }
    }
    if (g_gameQuery || SUCCEEDED(game->CreateQuery(D3DQUERYTYPE_EVENT, &g_gameQuery))) {
        g_gameQuery->Issue(D3DISSUE_END);
        while (g_gameQuery->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) YieldProcessor();
    }
    QueryPerformanceCounter(&z);
    g_split[2] += QpcMs(m, z);
    ++g_splitPub;
    MarkReady(slot, frameId);
    if (both) ++g_monoFrames; else ++g_pairs;
    return true;
}

bool Enqueue(IDirect3DDevice9* game, int buf, int slot, int eye, bool both, bool publish, uint64_t frameId) {
    if (slot < 0) return false;
    if (g_direct) return DirectCapture(game, slot, eye, both, publish, frameId);
    if (!g_useWorker) {
        // Default path: the copy into system memory is collected right here (on
        // classic D3D9 it can't overlap the game's next frame - measured
        // 2026-12-12, BUG-001). With vr.upload_worker the upload to the headset
        // side runs on the worker, which only touches the helper device.
        if (g_uploadWorker) WaitForSingleObject(g_bufFree[buf], 50);  // its last upload is normally long done
        if (!IssueReadback(game, buf) || !CollectReadback(buf)) {
            if (!publish) g_slotFailed[slot] = true;
            return false;
        }
        if (g_uploadWorker) return QueueJob(buf, slot, eye, both, publish, frameId, true);
        if (!UploadReadback(buf, slot, both, eye)) {
            if (!publish) g_slotFailed[slot] = true;
            return false;
        }
        if (publish) {
            if (g_slotFailed[slot]) {
                g_slotFailed[slot] = false;
                return false;
            }
            LARGE_INTEGER p0, p1;
            QueryPerformanceCounter(&p0);
            if (g_exQuery) {
                g_exQuery->Issue(D3DISSUE_END);
                while (g_exQuery->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) YieldProcessor();
            }
            QueryPerformanceCounter(&p1);
            g_split[2] += QpcMs(p0, p1);
            ++g_splitPub;
            MarkReady(slot, frameId);
            if (both) ++g_monoFrames; else ++g_pairs;
        }
        return true;
    }
    WaitForSingleObject(g_bufFree[buf], 50);  // normally free long ago
    if (!IssueReadback(game, buf)) return false;
    return QueueJob(buf, slot, eye, both, publish, frameId, false);
}
void SetNext(Kind kind, int eye, const FearVrRenderRequest& req, float movie = 0.0f) {
    AcquireSRWLockExclusive(&g_lock);
    g_job.kind = kind;
    g_job.eye = eye;
    g_job.req = req;
    g_job.movie = movie;
    g_job.pairInOne = false;
    EyeTarget t;
    if (kind != Kind::None) {
        t.valid = true;
        t.stereo = kind == Kind::Stereo;
        t.eye = eye;
        t.movie = movie > 0.0f;
        t.second = t.stereo && eye != g_pairFirst;
        t.pairInOne = g_job.pairInOne = t.stereo && (!t.movie || g_cinemaPlay.load()) && !t.second && g_direct && second_eye::Usable();
        const FearVrPose& o = req.eye[1 - eye].pose;
        t.otherPos[0] = o.px, t.otherPos[1] = o.py, t.otherPos[2] = o.pz;
        const FearVrEyeView& v = req.eye[eye];
        t.pos[0] = v.pose.px, t.pos[1] = v.pose.py, t.pos[2] = v.pose.pz;
        t.quat[0] = v.pose.qx, t.quat[1] = v.pose.qy, t.quat[2] = v.pose.qz, t.quat[3] = v.pose.qw;
        t.fov[0] = v.fov.angleLeft, t.fov[1] = v.fov.angleRight, t.fov[2] = v.fov.angleUp, t.fov[3] = v.fov.angleDown;
        t.headPos[0] = 0.5f * (req.eye[0].pose.px + req.eye[1].pose.px);
        t.headPos[1] = 0.5f * (req.eye[0].pose.py + req.eye[1].pose.py);
        t.headPos[2] = 0.5f * (req.eye[0].pose.pz + req.eye[1].pose.pz);
        t.recenterGeneration = req.recenterGeneration;
        // vr.headset_clock: the headset frame period, from successive requests
        static uint64_t lastReqNs = 0;
        static double periodNs = 1e9 / 72.0;
        const uint64_t ns = req.predictedDisplayTimeNs;
        if (ns > lastReqNs && lastReqNs) {
            const double d = static_cast<double>(ns - lastReqNs);
            if (d > 5e6 && d < 30e6) periodNs += 0.05 * (d - periodNs);
        }
        if (ns > lastReqNs) lastReqNs = ns;
        if (ns) {
            const uint64_t half = static_cast<uint64_t>(periodNs * 0.5);
            t.displayNs = ns + (t.second ? half : 0);
            t.minNextNs = t.stereo ? half : static_cast<uint64_t>(periodNs);
        }
        // vr.pair_clock: whole refreshes between the requests (the headset program names the
        // refresh rate in the top byte of the flags; SteamVR's own times wobble a little)
        // (whole numbers: times this large lose milliseconds in Direct3D 9's low-precision mode)
        static uint64_t rawNs = 0, evenNs = 0;
        const unsigned hz = req.flags >> 24;
        if (ns && hz >= 30) {
            const uint64_t refresh = 1000000000ULL / hz;
            if (ns != rawNs) {
                const uint64_t step = ns - rawNs;
                const uint64_t n = (step + refresh / 2) / refresh;
                evenNs = !rawNs || ns < rawNs || step > 250000000ULL ? ns : evenNs + (n < 1 ? 1 : n) * refresh;
                rawNs = ns;
            }
            if ((t.pairInOne || (g_cinemaPlay.load() && !t.stereo)) && live_config::Get()->GetBool("vr.pair_clock") && live_config::Get()->GetBool("vr.steamvr_fills_in")) {
                t.pairClock = true;
                t.displayNs = evenNs;
                t.minNextNs = refresh;
            }
        }
    }
    g_next = t;
    ReleaseSRWLockExclusive(&g_lock);
    if (kind == Kind::Stereo) {  // BUG-019: how the headset's two eye views relate (every 10 s)
        static DWORD last = 0;
        const DWORD now = GetTickCount();
        if (now - last >= 10000) {
            last = now;
            const FearVrPose& a = req.eye[0].pose;
            const FearVrPose& b = req.eye[1].pose;
            const float dot = std::fabs(a.qx * b.qx + a.qy * b.qy + a.qz * b.qz + a.qw * b.qw);
            const float ang = 2.0f * std::acos(dot > 1.0f ? 1.0f : dot) * 57.29578f;
            const float dx = b.px - a.px, dy = b.py - a.py, dz = b.pz - a.pz;
            LOG_I("xr_bridge: eye views: %.1f mm apart, turned %.2f deg from each other; fov L %.3f %.3f %.3f %.3f R %.3f %.3f %.3f %.3f",
                  std::sqrt(dx * dx + dy * dy + dz * dz) * 1000.0f, ang, req.eye[0].fov.angleLeft, req.eye[0].fov.angleRight,
                  req.eye[0].fov.angleUp, req.eye[0].fov.angleDown, req.eye[1].fov.angleLeft, req.eye[1].fov.angleRight,
                  req.eye[1].fov.angleUp, req.eye[1].fov.angleDown);
        }
    }
}

// The newest request; if it is the one just finished, wait (bounded) for the next.
bool NextRequest(uint64_t finishedId, FearVrRenderRequest& out) {
    if (!ReadRequest(out)) return false;
    if (out.frameId != finishedId) return true;
    // vr.publish_when_ready: nothing is drawn while we wait here, so hand the
    // finished pair over from here (the headset program may be waiting for it)
    while (g_late.on && !PublishLate(false)) {
        WaitForSingleObject(g_requestEvent, 1);
        if (!ReadRequest(out)) return false;
        if (out.frameId != finishedId) return true;
    }
    // vr.steamvr_fills_in: SteamVR may ask for a picture only every 28 ms or more
    const DWORD limit = live_config::Get()->GetBool("vr.steamvr_fills_in") ? 60 : kRequestWaitMs;
    if (FakeHeadset()) {  // wait for the next made-up headset frame, like the real one
        const DWORD t0 = time_scale::RealTicks();
        const DWORD nap = live_config::Get()->GetBool("vr.request_wait_sleeps") ? 1 : 0;
        while (FakeTick() == finishedId && time_scale::RealTicks() - t0 < kRequestWaitMs) Sleep(nap);
        return ReadRequest(out);
    }
    LARGE_INTEGER w0, w1;
    QueryPerformanceCounter(&w0);
    bool ok;
    if (live_config::Get()->GetBool("vr.wait_for_new_request")) {
        // BUG-015: the wake-up signal can be left over from an earlier request, so a
        // wake-up does not mean a new request exists. Waking early drew a hidden
        // frame with no headset moment, and the game clock ran ~7 ms ahead for it:
        // the camera's extra step 1-2 times a second. Keep waiting (same 20 ms limit).
        const DWORD start = time_scale::RealTicks();
        const DWORD w = WaitForSingleObject(g_requestEvent, limit);
        ok = ReadRequest(out);
        if (!(ok && out.frameId != finishedId)) {
            if (w == WAIT_OBJECT_0) ++g_staleWakes;
            // the stale signal is used up: sleep until the next one (the headset
            // program signals with every new request). vr.request_wait_sleeps off =
            // the old busy loop, which kept a CPU core at 100% (BUG-015).
            const bool sleeps = live_config::Get()->GetBool("vr.request_wait_sleeps");
            for (DWORD spent = time_scale::RealTicks() - start; spent < limit;
                 spent = time_scale::RealTicks() - start) {
                if (sleeps) WaitForSingleObject(g_requestEvent, limit - spent);
                else Sleep(0);
                ok = ReadRequest(out);
                if (ok && out.frameId != finishedId) break;
            }
            if (!(ok && out.frameId != finishedId)) ++g_waitTimeouts;
        }
    } else {
        if (WaitForSingleObject(g_requestEvent, limit) != WAIT_OBJECT_0) ++g_waitTimeouts;
        ok = ReadRequest(out);
    }
    QueryPerformanceCounter(&w1);
    g_waitMs += QpcMs(w0, w1);
    g_lastWaitOne += QpcMs(w0, w1);
    return ok;
}

void LogStats() {
    static DWORD last = time_scale::RealTicks();
    const DWORD now = time_scale::RealTicks();
    if (now - last < 10000) return;
    last = now;
    LOG_I("xr_bridge: host=%s stereo_pairs=%llu flat_frames=%llu dropped=%llu wait_timeouts=%llu stale_wakes=%llu no_target_frames=%llu copy_avg=%.2fms copy_max=%.2fms (unused %.2f collect %.2f upload %.2f publish %.2f)",
          HostReady() ? "connected" : "waiting", static_cast<unsigned long long>(g_pairs),
          static_cast<unsigned long long>(g_monoFrames), static_cast<unsigned long long>(g_dropped),
          static_cast<unsigned long long>(g_waitTimeouts), static_cast<unsigned long long>(g_staleWakes),
          static_cast<unsigned long long>(g_noTarget), g_copySamples ? g_copyMsSum / g_copySamples : 0.0, g_copyMsMax,
          g_copySamples ? g_partMs[0] / g_copySamples : 0.0, g_copySamples ? g_partMs[1] / g_copySamples : 0.0,
          g_copySamples ? g_partMs[2] / g_copySamples : 0.0, g_copySamples ? g_partMs[3] / g_copySamples : 0.0);
    for (double& p : g_partMs) p = 0;
    if (g_pairsSeen) {
        LOG_I("xr_bridge: missed headset frames: %llu times, %llu frames, over %llu pairs (stutter)",
              static_cast<unsigned long long>(g_skipEvents), static_cast<unsigned long long>(g_skipFrames),
              static_cast<unsigned long long>(g_pairsSeen));
        g_skipEvents = g_skipFrames = g_pairsSeen = 0;
    }
    if (g_presents)
        LOG_I("xr_bridge: per frame: game %.2fms, bridge %.2fms (of which waiting for the headset %.2fms), %llu frames",
              g_gameMs / g_presents, g_bridgeMs / g_presents, g_waitMs / g_presents, static_cast<unsigned long long>(g_presents));
    if (g_splitN && g_direct)
        LOG_I("xr_bridge: per eye: GPU copy queued in %.2fms; per published pair: waiting for the GPU %.2fms (%llu eyes)",
              g_split[1] / g_splitN, g_splitPub ? g_split[2] / g_splitPub : 0.0, static_cast<unsigned long long>(g_splitN));
    else if (g_splitN)
        LOG_I("xr_bridge: per copy: GPU still drawing %.2fms, readback %.2fms; per published image: upload wait %.2fms (%llu copies)",
              g_split[0] / g_splitN, g_split[1] / g_splitN, g_splitPub ? g_split[2] / g_splitPub : 0.0,
              static_cast<unsigned long long>(g_splitN));
    if (g_benchN)
        LOG_I("xr_bridge: bench: game thread held %.2fms per eye copy (%llu copies)", g_benchMs / g_benchN,
              static_cast<unsigned long long>(g_benchN));
    g_benchMs = 0;
    g_benchN = 0;
    g_split[0] = g_split[1] = g_split[2] = 0;
    g_splitN = g_splitPub = 0;
    g_gameMs = g_waitMs = g_bridgeMs = 0;
    g_presents = 0;
    g_copyMsSum = g_copyMsMax = 0;
    g_copySamples = 0;
}

}  // namespace

void OnDeviceCreated(IDirect3DDevice9* game) {
    if (g_started) return;
    g_started = true;
    if (!live_config::Get()->GetBool("features.vr_enabled")) {
        g_status = "off(features.vr_enabled=false)";
        LOG_I("xr_bridge: headset off (features.vr_enabled = false)");
        return;
    }
    if (!CreateIpc() || !CreateHelperDevice() || !StartWorker()) {
        g_status = "failed(setup)";
        LOG_E("xr_bridge: setup failed (error %lu) - flat screen only", GetLastError());
        return;
    }
    IDirect3DDevice9Ex* ex = nullptr;
    if (game && SUCCEEDED(game->QueryInterface(__uuidof(IDirect3DDevice9Ex), reinterpret_cast<void**>(&ex))) && ex) {
        ex->Release();
        g_direct = true;  // vr.d3d9ex made the game's device an Ex device
    }
    LOG_I("xr_bridge: eye pictures go %s", g_direct ? "straight to the headset on the GPU (D3D9Ex)"
                                                    : "through system memory (classic D3D9)");
    SetFlag(FEARVR_BF_GAME_READY | FEARVR_BF_SHARED_SUPPORTED | (g_direct ? 0u : FEARVR_BF_CPU_FALLBACK), true);
    g_status = LaunchHost() ? "started" : "no-host";
}

struct PresentTimer {
    LARGE_INTEGER enter;
    PresentTimer() {
        QueryPerformanceCounter(&enter);
        g_lastGameMs = g_leaveTick.QuadPart ? QpcMs(g_leaveTick, enter) : 0.0;
        g_gameMs += g_lastGameMs;
        ex_pools::TakeFrame(g_lastCreates, g_lastCreateMs, g_lastLockMs);
        g_lastSlept = sleep_watch::TakeSleptMs();  // Harry Potter's sleep watch
        ++g_presents;
    }
    ~PresentTimer() {
        QueryPerformanceCounter(&g_leaveTick);
        g_bridgeMs += QpcMs(enter, g_leaveTick);
    }
};

// BUG-008: steps of one OnPresent, logged when it takes over 30 ms
struct StepClock {
    LARGE_INTEGER t0, last;
    double ms[4] = {};
    int kindBefore = 0;
    StepClock() { QueryPerformanceCounter(&t0), last = t0; }
    void Mark(int i) {
        LARGE_INTEGER n;
        QueryPerformanceCounter(&n);
        ms[i] = QpcMs(last, n);
        last = n;
    }
    ~StepClock() {
        LARGE_INTEGER n;
        QueryPerformanceCounter(&n);
        const double total = QpcMs(t0, n);
        static int logged = 0;
        if (total > 30.0 && logged++ < 20)
            LOG_I("xr_bridge: slow hand-off %.1f ms (bench %.1f, stats %.1f, hand over %.1f, next frame %.1f; job was %d, now %d)",
                  total, ms[0], ms[1], ms[2], QpcMs(last, n), kindBefore, static_cast<int>(g_job.kind));
    }
};

void PollPublish() { PublishLate(false); }

void OnPresent(IDirect3DDevice9* game) {
    if (!g_shared || !g_devEx) return;
    PublishLate(false);
    PresentTimer timer;
    StepClock steps;
    steps.kindBefore = static_cast<int>(g_job.kind);
    if (g_bench && g_job.kind == Kind::None) {
        // dev.bridge_bench: no headset is asking for pictures; time one eye copy
        // per frame as if it were (never set while playing)
        // same path as one headset eye, without publishing it
        static int buf = 0;
        static LARGE_INTEGER last{};
        LARGE_INTEGER now, done;
        QueryPerformanceCounter(&now);
        const bool due = QpcMs(last, now) >= 6.9;  // one eye per 144 Hz tick, like the headset
        if (!due) {
        } else if (g_uploadWorker || g_useWorker) {
            Enqueue(game, buf, 0, buf, false, false, 0);
            if (g_direct && (g_gameQuery || SUCCEEDED(game->CreateQuery(D3DQUERYTYPE_EVENT, &g_gameQuery)))) {  // what publishing waits for
                g_gameQuery->Issue(D3DISSUE_END);
                while (g_gameQuery->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) YieldProcessor();
            }
        } else if (IssueReadback(game, buf) && FinishReadback(buf, 0, false, buf) && g_exQuery) {
            LARGE_INTEGER p0, p1;
            QueryPerformanceCounter(&p0);
            g_exQuery->Issue(D3DISSUE_END);
            while (g_exQuery->GetData(nullptr, 0, D3DGETDATA_FLUSH) == S_FALSE) YieldProcessor();
            QueryPerformanceCounter(&p1);
            g_split[2] += QpcMs(p0, p1);
            ++g_splitPub;
        }
        if (due) {
            QueryPerformanceCounter(&done);
            g_benchMs += QpcMs(now, done);
            ++g_benchN;
            last = now;
            g_slotFailed[0] = false;
            buf ^= 1;
        }
    }
    steps.Mark(0);
    InterlockedIncrement64(reinterpret_cast<volatile LONG64*>(&g_shared->gameHeartbeat));
    LogStats();
    ex_pools::LogStats();
    steps.Mark(1);
    if (!HostReady()) {
        if (g_job.kind != Kind::None) {
            ReleaseSlot(g_pairSlot);
            g_pairSlot = -1;
            SetFlag(FEARVR_BF_STEREO_ACTIVE, false);
            SetNext(Kind::None, 0, {});
        }
        g_status = "waiting-for-host";
        return;
    }
    g_status = "connected";

    // 1) hand over what this frame drew (the copy itself runs on the worker)
    const FrameJob job = g_job;
    uint64_t finished = 0;
    bool haveNext = false;  // stereo: the next request was already fetched
    FearVrRenderRequest nextReq{};
    if (job.kind == Kind::Stereo) {
        const int e = job.eye & 1;
        g_eyeGame[e] = g_lastGameMs;
        g_eyeCreates[e] = g_lastCreates;
        g_eyeCreateMs[e] = g_lastCreateMs;
        g_eyeLockMs[e] = g_lastLockMs;
        hitch_probe::LastParts(g_eyeParts[e][0], g_eyeParts[e][1], g_eyeParts[e][2]);  // Harry Potter's frame parts
        g_eyeSlept[e] = g_lastSlept;
    }
    if (job.kind == Kind::Stereo && job.pairInOne) {
        const int slot = ClaimSlot();
        if (slot >= 0) g_slotMovie[slot] = job.movie, g_slotShape[slot] = g_frameShape;
        // switched to or from the 3D movie screen while this was drawn: not a picture for what is shown now
        if (slot < 0 || (g_wantMovie.load() > 0.0f) != (job.movie > 0.0f) || !DirectCapture(game, slot, job.eye, false, true, job.req.frameId, true)) {
            ReleaseSlot(slot);
            ++g_dropped;
        }
        finished = job.req.frameId;
        if (g_wantStereo.load()) haveNext = NextRequest(job.req.frameId, nextReq);
    } else if (job.kind == Kind::Stereo) {
        if (job.eye == g_pairFirst) {
            g_pairSlot = ClaimSlot();
            if (g_pairSlot >= 0) g_slotMovie[g_pairSlot] = job.movie, g_slotShape[g_pairSlot] = g_frameShape;
            if (!Enqueue(game, 0, g_pairSlot, job.eye, false, false, job.req.frameId)) {
                ReleaseSlot(g_pairSlot);
                g_pairSlot = -1;
                ++g_dropped;
                finished = job.req.frameId;  // still wait for the next headset frame (never race)
            }
        } else if (g_pairSlot >= 0) {
            // switched between the headset view and the 3D movie screen while this eye was
            // drawn: the two pictures don't belong together - don't show the pair
            const bool mixed = (g_wantMovie.load() > 0.0f) != (job.movie > 0.0f);
            if (mixed || !Enqueue(game, 1, g_pairSlot, job.eye, false, true, job.req.frameId)) {
                Drain();  // let the left eye's job finish, then give the slot back
                g_slotFailed[g_pairSlot] = false;
                ReleaseSlot(g_pairSlot);
                ++g_dropped;
            }
            g_pairSlot = -1;
            finished = job.req.frameId;
            if (g_wantStereo.load()) haveNext = NextRequest(job.req.frameId, nextReq);
        }
    } else if (job.kind == Kind::Mono) {
        const int slot = ClaimSlot();
        if (slot >= 0) g_slotMovie[slot] = 0.0f, g_slotShape[slot] = g_frameShape;
        if (!Enqueue(game, 0, slot, 0, true, true, job.req.frameId)) {
            ReleaseSlot(slot);
            ++g_dropped;
        }
        finished = job.req.frameId;
    }
    if (finished) g_lastDone = finished;
    steps.Mark(2);

    // 2) set up the next frame
    FearVrRenderRequest req{};
    const bool stereo = g_wantStereo.load();
    const float movie = stereo ? g_wantMovie.load() : 0.0f;
    if (g_pairSlot >= 0 && (!stereo || (movie > 0.0f) != (job.movie > 0.0f))) {
        // switched to the flat screen between the two eyes (pause, cutscene): the
        // right eye will never come, so give the half-written pair back. Before
        // this fix each such switch leaked a slot; after a few the game ran
        // unpaced at ~500 fps and the headset starved (PLAYTEST-4j, BUG-012).
        Drain();
        g_slotFailed[g_pairSlot] = false;
        ReleaseSlot(g_pairSlot);
        g_pairSlot = -1;
        finished = job.req.frameId;
        g_lastDone = finished;
        LOG_D("xr_bridge: half-drawn pair given back (switched to the flat screen)");
    }
    SetFlag(FEARVR_BF_STEREO_ACTIVE, stereo && movie <= 0.0f);  // movie pairs go on the flat screen
    if (stereo && job.kind == Kind::Stereo && job.eye == g_pairFirst && g_pairSlot >= 0) {
        SetNext(Kind::Stereo, 1 - g_pairFirst, job.req, job.movie);  // other eye of the same headset frame
        return;
    }
    if (stereo) {
        // left eye of the next headset frame; hold the game (<= 20 ms) until it exists
        if (haveNext) req = nextReq;
        g_lastWaitOne = haveNext ? g_lastWaitOne : 0.0;
        const bool got = (haveNext || NextRequest(g_lastDone, req)) && req.frameId != g_lastDone;
        if (got && job.kind == Kind::Stereo && g_lastDone && req.frameId > g_lastDone) {
            ++g_pairsSeen;
            const uint64_t skipped = req.frameId - g_lastDone - 1;
            if (skipped) {
                ++g_skipEvents;
                g_skipFrames += skipped;
                const DWORD t = time_scale::RealTicks();
                if (t - g_skipLogTick > 60000) g_skipLogged = 0, g_skipLogTick = t;
                if (g_skipLogged++ < 40)
                    LOG_I("xr_bridge: headset frames missed %llu - last pair: left eye %.2f ms, right eye %.2f ms in the game "
                          "(of which slept %.1f+%.1f, mod %.1f+%.1f, Present %.1f+%.1f, frame clock %.1f+%.1f; created %d+%d stand-ins %.2f+%.2f ms, locks %.2f+%.2f ms); waited %.2f ms for this request",
                          static_cast<unsigned long long>(skipped), g_eyeGame[0], g_eyeGame[1], g_eyeSlept[0], g_eyeSlept[1], g_eyeParts[0][0], g_eyeParts[1][0],
                          g_eyeParts[0][1], g_eyeParts[1][1], g_eyeParts[0][2], g_eyeParts[1][2], g_eyeCreates[0], g_eyeCreates[1],
                          g_eyeCreateMs[0], g_eyeCreateMs[1], g_eyeLockMs[0], g_eyeLockMs[1], g_lastWaitOne);
            }
        }
        g_lastWaitOne = 0.0;
        if (got) {
            const int first = live_config::Get()->GetBool("vr.right_eye_first") ? 1 : 0;
            if (first != g_pairFirst) LOG_I("xr_bridge: %s eye drawn first from now on (vr.right_eye_first)", first ? "right" : "left");
            g_pairFirst = first;
            {   // BUG-019 test: tell the headset program which step to keep the right eye's picture ring at
                static std::string sentStep;
                const std::string& step = live_config::Get()->GetString("vr.right_eye_buffer_step");
                if (step != sentStep) {
                    sentStep = step;
                    FILE* f = nullptr;
                    if (_wfopen_s(&f, (entry::ModDir() + L"\\lhobvr-eyestep.txt").c_str(), L"w") == 0 && f) {
                        fprintf(f, "%s\n", step == "off" ? "-1" : step.c_str());
                        fclose(f);
                    }
                    LOG_I("xr_bridge: right eye picture ring step %s (vr.right_eye_buffer_step)", step.c_str());
                }
            }
            SetNext(Kind::Stereo, first, req, movie);
        }
        else {
            ++g_noTarget;  // a frame drawn with no headset moment (hidden; the game clock still steps)
            SetNext(Kind::None, 0, {});
        }
        return;
    }
    // flat screen (menus, loading, cutscene screen). vr.flat_pace (default on):
    // one game frame per headset frame, holding the game (<= 20 ms) like stereo
    // does, so animation steps evenly at the headset's rate; off: never hold
    // the game and copy at most one frame per headset frame (game runs
    // unlimited, motion choppy - PLAYTEST-4d)
    // Also while fast-forwarding: switching pacing off then made the intro
    // choppy (A presses flick fast-forward on and off, PLAYTEST-4f).
    static const bool pace = live_config::Get()->GetBool("vr.flat_pace");
    if ((pace ? NextRequest(g_lastDone, req) : ReadRequest(req)) && req.frameId != g_lastDone)
        SetNext(Kind::Mono, 0, req);
    else
        SetNext(Kind::None, 0, {});
}

void OnPreReset() {
    second_eye::OnPreReset();
    Drain();
    ReleaseSlot(g_pairSlot);
    g_pairSlot = -1;
    if (g_direct) ReleaseTextures();  // they live on the game device: made again after the reset
    for (auto*& s : g_gameSys)  // re-made at the new size on the next capture
        if (s) s->Release(), s = nullptr;
    g_w = g_h = 0;
}

void Shutdown() {
    SetFlag(FEARVR_BF_GAME_READY | FEARVR_BF_STEREO_ACTIVE, false);
}

EyeTarget NextEye() {
    AcquireSRWLockShared(&g_lock);
    EyeTarget t = g_next;
    ReleaseSRWLockShared(&g_lock);
    return t;
}

void SetWantStereo(bool want) { g_wantStereo = want; }
void SetWantMovie(float crop) { g_wantMovie = crop; }
void SetCinemaPlay(bool on) { g_cinemaPlay = on; }
void SetFrameShape(float heightToWidth) { g_frameShape = heightToWidth; }

void SetEyeFade(int eye, bool on, const float q[4], float gameTanX, float gameTanY, float width, float eyeTanX,
                float eyeTanY, float window, float away, bool level, float pitch) {
    if (eye < 0 || eye >= FEARVR_EYE_COUNT) return;
    FearVrGameCameraSample f{};
    if (on) {
        f.flags = FEARVR_GCF_LHPVR_FADE;
        if (level) {  // host patch 0020: level edges; bits 18..30 = the game camera's pitch
            const float p = std::fmax(-1.5f, std::fmin(1.5f, pitch));
            f.flags |= 0x00020000u | (static_cast<uint32_t>(std::lround(p * 2000.0f) + 4096) << 18);
        }
        f.pose.qx = q[0], f.pose.qy = q[1], f.pose.qz = q[2], f.pose.qw = q[3];
        f.pose.px = gameTanX, f.pose.py = gameTanY, f.pose.pz = width;
        memcpy(&f.reserved0[0], &eyeTanX, sizeof(float));
        memcpy(&f.reserved0[1], &eyeTanY, sizeof(float));
        memcpy(&f.frameId, &window, sizeof(float));  // host patch 0003: window size
        memcpy(reinterpret_cast<char*>(&f.frameId) + 4, &away, sizeof(float));  // host patch 0004: outside the play area
    }
    AcquireSRWLockExclusive(&g_fadeLock);
    g_fade[eye] = f;
    ReleaseSRWLockExclusive(&g_fadeLock);
}
bool StereoActive() { return g_wantStereo.load() && HostReady(); }
bool HeadsetPaced() {
    static const bool flatPace = live_config::Get()->GetBool("vr.flat_pace");
    return HostReady() && (g_wantStereo.load() || flatPace);
}
bool HostConnected() { return HostReady(); }
const char* StatusText() { return g_status; }

// ---- controllers (Stage 3) -------------------------------------------------------------
namespace {
uint64_t Seq(volatile uint64_t* p) {
    return static_cast<uint64_t>(InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(p), 0, 0));
}
SRWLOCK g_inputLock = SRWLOCK_INIT;
uint64_t g_lastSampleId = 0;
DWORD g_lastSampleTick = 0;
uint64_t g_hapticId = 0;
}  // namespace

const char* g_inputStatus = "not read yet";
const char* InputStatus() { return g_inputStatus; }

bool ReadInput(FearVrInputState& out) {
    if (!HostReady()) {
        g_inputStatus = "headset host not connected";
        return false;
    }
    FearVrInputState s{};
    bool ok = false;
    for (int tries = 0; tries < 8 && !ok; ++tries) {
        const uint64_t a = Seq(&g_shared->inputSequence);
        if (a == 0 || (a & 1ULL)) {
            YieldProcessor();
            continue;
        }
        MemoryBarrier();
        s = g_shared->input;
        MemoryBarrier();
        ok = Seq(&g_shared->inputSequence) == a;
    }
    if (!ok || (s.flags & FEARVR_IF_VALID) == 0) {
        g_inputStatus = "no controller data from the host";
        return false;
    }
    if ((s.flags & FEARVR_IF_FOCUSED) == 0) {
        g_inputStatus = "SteamVR has not given this game input focus (headset off, or SteamVR menu open)";
        return false;
    }
    // stale: the host stopped publishing (hung, closed, headset asleep)
    AcquireSRWLockExclusive(&g_inputLock);
    const DWORD now = GetTickCount();
    if (s.sampleId != g_lastSampleId) {
        g_lastSampleId = s.sampleId;
        g_lastSampleTick = now;
    }
    const bool fresh = now - g_lastSampleTick < 250;
    ReleaseSRWLockExclusive(&g_inputLock);
    if (!fresh) {
        g_inputStatus = "the host stopped sending controller data";
        return false;
    }
    g_inputStatus = "ok";
    out = s;
    return true;
}

void Haptic(uint32_t handMask, float amplitude, float seconds) {
    if (!HostReady() || handMask == 0) return;
    FearVrHapticRequest r{};
    r.requestId = ++g_hapticId;
    r.durationNs = static_cast<uint64_t>((seconds > 0.0f ? seconds : 0.001f) * 1e9f);
    r.amplitude = amplitude < 0.0f ? 0.0f : (amplitude > 1.0f ? 1.0f : amplitude);
    r.frequency = 0.0f;  // runtime default
    r.handMask = handMask;
    r.flags = FEARVR_HF_VALID;
    auto* seq = reinterpret_cast<volatile LONG64*>(&g_shared->hapticSequence);
    InterlockedIncrement64(seq);  // odd: writing
    MemoryBarrier();
    g_shared->haptic = r;
    MemoryBarrier();
    InterlockedIncrement64(seq);  // even: complete
}

}  // namespace lhobvr::xr_bridge
