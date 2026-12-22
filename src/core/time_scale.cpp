#include "core/time_scale.h"

#include <windows.h>
#include <intrin.h>

#include <MinHook.h>

#include <atomic>
#include <cmath>
#include <cstdint>

#include "core/config.h"
#include "diagnostics/log.h"

namespace lhobvr::time_scale {
namespace {

using QPC_t = BOOL(WINAPI*)(LARGE_INTEGER*);
using GTC_t = DWORD(WINAPI*)();
QPC_t g_realQpc = nullptr;
GTC_t g_realGtc = nullptr;
bool g_installed = false;

SRWLOCK g_lock = SRWLOCK_INIT;
Clock g_qpc, g_gtc;
std::atomic<double> g_wanted{1.0};
std::atomic<double> g_hold{1.0};
double g_applied = 1.0;

// vr.even_frame_clock (BUG-010): in 3D the game draws two frames per headset
// frame, ~2 ms apart then ~12 ms apart (the wait for the headset sits in
// Present). The game's physics steps by the time between frames, and those
// uneven steps flung objects through floors until its clean-up crashed. While
// even is on, every frame starts one average frame time after the previous
// one: time spent inside Present is hidden from the game, or added, as needed.
int64_t g_hidden = 0;        // game time held back, QPC ticks (subtracted from both clocks)
int64_t g_lastOut = 0;
int64_t g_lastGtcOut = INT64_MIN;  // latest GetTickCount value handed out (never backwards)

// The mod's own timers (controller freshness, logs, polling) need real time:
// only the game and other code get the adjusted clock. Before this, the even
// clock's small holds made the controller check think the host had gone
// quiet, dropping the stick for a frame now and then (PLAYTEST-4j).
bool FromThisMod(void* ret) {
    static uintptr_t base = 0, end = 0;
    if (!base) {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&FromThisMod), &self);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(self);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const BYTE*>(self) + dos->e_lfanew);
        end = reinterpret_cast<uintptr_t>(self) + nt->OptionalHeader.SizeOfImage;
        base = reinterpret_cast<uintptr_t>(self);
    }
    const auto r = reinterpret_cast<uintptr_t>(ret);
    return r >= base && r < end;
}       // latest QPC value handed to the game
int64_t g_frameStart = 0;    // game time at the start of the current frame
int64_t g_lastReal = 0;      // real QPC at the last frame boundary
int64_t g_cap = INT64_MAX;   // even clock: game time stops here until the next frame starts
// vr.freeze_clock_in_frame (BUG-015): on the even clock, game time stands at the
// frame's start for the whole frame. Code that reads the clock part-way through
// a frame (the camera's turning did) otherwise sees how long the frame has run
// so far, which varies, and turns unevenly.
bool g_freeze = false;
double g_stepSec = 1.0 / 144.0;
int64_t g_freq = 1;

void ApplyIfChanged() {
    const double want = g_wanted.load();
    if (want == g_applied) return;
    LARGE_INTEGER q;
    g_realQpc(&q);
    const int64_t t = g_realGtc();
    g_qpc.SetScale(q.QuadPart, want);
    g_gtc.SetScale(t, want);
    g_applied = want;
}

// Even clock: past the cap the clock stands still, but for at most 50 ms (the
// headset wait is at most 20 ms), so a loading screen waiting for time to pass
// can never hang; after that it runs on, 50 ms behind.
int64_t Paused(int64_t t) {
    if (g_cap == INT64_MAX) return 0;
    const int64_t stop = g_freeze ? g_frameStart : g_cap;
    if (t <= stop) return 0;
    const int64_t over = t - stop, most = g_freq / 20;
    return over < most ? over : most;
}

BOOL WINAPI HookQpc(LARGE_INTEGER* out) {
    if (!out || FromThisMod(_ReturnAddress())) return g_realQpc(out);
    LARGE_INTEGER real;
    const BOOL ok = g_realQpc(&real);
    AcquireSRWLockExclusive(&g_lock);
    ApplyIfChanged();
    out->QuadPart = g_qpc.At(real.QuadPart) - g_hidden;
    out->QuadPart -= Paused(out->QuadPart);                     // even clock: wait at the next frame's start
    if (out->QuadPart < g_lastOut) out->QuadPart = g_lastOut;  // never backwards
    g_lastOut = out->QuadPart;
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

DWORD WINAPI HookGtc() {
    const DWORD real = g_realGtc();
    if (FromThisMod(_ReturnAddress())) return real;
    AcquireSRWLockExclusive(&g_lock);
    ApplyIfChanged();
    // GetTickCount wraps at 2^32 ms; track it as 64-bit relative to the anchor.
    const int64_t r = g_gtc.realBase + static_cast<int32_t>(real - static_cast<DWORD>(g_gtc.realBase));
    int64_t ms = g_gtc.At(r) - g_hidden * 1000 / g_freq;
    if (g_cap != INT64_MAX) {  // even clock: GetTickCount waits at the cap like QPC does
        LARGE_INTEGER q;
        g_realQpc(&q);
        ms -= Paused(g_qpc.At(q.QuadPart) - g_hidden) * 1000 / g_freq;
    }
    if (ms < g_lastGtcOut) ms = g_lastGtcOut;  // never backwards (the game and timers subtract ticks)
    g_lastGtcOut = ms;
    const DWORD out = static_cast<DWORD>(ms);
    ReleaseSRWLockExclusive(&g_lock);
    return out;
}

bool HookApi(const char* name, void* detour, void** original) {
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    void* target = k ? reinterpret_cast<void*>(GetProcAddress(k, name)) : nullptr;
    if (!target) return false;
    return MH_CreateHook(target, detour, original) == MH_OK && MH_EnableHook(target) == MH_OK;
}

}  // namespace

bool Install() {
    if (g_installed) return true;
    const auto cfg = live_config::Get();
    if (!cfg->GetBool("dev.fast_forward") && !cfg->GetBool("cutscene.fast_forward_hold") &&
        !cfg->GetBool("vr.even_frame_clock"))
        return false;
    LARGE_INTEGER fq;
    QueryPerformanceFrequency(&fq);
    g_freq = fq.QuadPart > 0 ? fq.QuadPart : 1;
    // Anchor both clocks at "now" with scale 1 before anything reads them.
    g_realQpc = reinterpret_cast<QPC_t>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryPerformanceCounter"));
    g_realGtc = reinterpret_cast<GTC_t>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetTickCount"));
    LARGE_INTEGER q;
    g_realQpc(&q);
    g_qpc = {q.QuadPart, q.QuadPart, 1.0};
    g_gtc = {static_cast<int64_t>(g_realGtc()), static_cast<int64_t>(g_realGtc()), 1.0};
    if (!HookApi("QueryPerformanceCounter", reinterpret_cast<void*>(&HookQpc), reinterpret_cast<void**>(&g_realQpc)) ||
        !HookApi("GetTickCount", reinterpret_cast<void*>(&HookGtc), reinterpret_cast<void**>(&g_realGtc))) {
        LOG_E("time_scale: clock hooks failed - fast-forward off");
        return false;
    }
    g_installed = true;
    LOG_I("time_scale: game clock hooks ready (dev fast-forward %s, hold-to-fast-forward %s)",
          cfg->GetBool("dev.fast_forward") ? "on" : "off", cfg->GetBool("cutscene.fast_forward_hold") ? "on" : "off");
    return true;
}

void OnPresent() {
    if (!g_installed) return;
    const auto cfg = live_config::Get();
    double s = cfg->GetBool("dev.fast_forward") ? cfg->GetFloat("dev.time_scale") : 1.0;
    if (g_hold.load() > 1.0) s = g_hold.load();
    if (s != g_wanted.load()) {
        g_wanted = s;
        LOG_I("time_scale: game clock x%.2f", s);
    }
}

// vr.headset_clock (BUG-013): each frame's game time steps by exactly the time
// between the headset moments its picture is shown, so motion on screen is
// even. The average-frame-time clock (below) still runs when that is unknown.
uint64_t g_dispNs = 0, g_dispMinNext = 0, g_lastDispNs = 0;
unsigned g_byDisplay[2] = {}, g_clamped = 0, g_snapped = 0, g_owed = 0;
// vr.display_step_account (BUG-015): game time given to frames that started
// before their headset moment was known; taken off the next known step, so
// the game never runs a slot ahead (the extra-big camera step 1-2 a second)
int64_t g_ahead = 0;
StepInfo g_info;
StepInfo LastStep() {
    AcquireSRWLockShared(&g_lock);
    const StepInfo v = g_info;
    ReleaseSRWLockShared(&g_lock);
    return v;
}
int64_t GameFrameStart(int64_t* freq) {
    AcquireSRWLockShared(&g_lock);
    const int64_t v = g_frameStart;
    if (freq) *freq = g_freq;
    ReleaseSRWLockShared(&g_lock);
    return v;
}
void SetNextDisplay(uint64_t displayNs, uint64_t minNextNs) {
    AcquireSRWLockExclusive(&g_lock);
    g_dispNs = displayNs, g_dispMinNext = minNextNs;
    ReleaseSRWLockExclusive(&g_lock);
}

void FrameBoundary(bool even) {
    if (!g_installed) return;
    const bool freeze = live_config::Get()->GetBool("vr.freeze_clock_in_frame");
    LARGE_INTEGER real;
    g_realQpc(&real);
    AcquireSRWLockExclusive(&g_lock);
    ApplyIfChanged();
    const int64_t now = g_qpc.At(real.QuadPart) - g_hidden;  // game time if nothing changes
    if (g_lastReal) {
        // average real time per frame (clamped: a loading hitch must not become a giant step)
        double dt = static_cast<double>(real.QuadPart - g_lastReal) / g_freq;
        if (dt > 0.05) dt = 0.05;
        g_stepSec += 0.05 * (dt - g_stepSec);
    }
    g_lastReal = real.QuadPart;
    if (even && g_frameStart) {
        // catch up time held back (after hitches) gently: at most 0.5 ms per frame
        double catchUp = static_cast<double>(g_hidden) / g_freq * 0.02;
        if (catchUp > 0.0005) catchUp = 0.0005;
        if (catchUp < -0.0005) catchUp = -0.0005;
        // this frame starts where the last one's slot ended (the cap the clock waited at)
        int64_t target = g_cap != INT64_MAX ? g_cap : g_frameStart + static_cast<int64_t>(g_stepSec * g_applied * g_freq);
        double dispStep = 0.0;
        if (g_dispNs && g_lastDispNs && g_dispNs > g_lastDispNs) dispStep = (g_dispNs - g_lastDispNs) / 1e9;
        const bool byDisplay = dispStep > 0.001 && dispStep < 0.06 && g_dispMinNext;
        if (byDisplay) {
            if (catchUp > 0.0002) catchUp = 0.0002;
            if (catchUp < -0.0002) catchUp = -0.0002;
            // BUG-015: the headset's predicted display times wobble by ~0.7 ms; a
            // short step made the game hold a frame still (1-2 a second, the
            // regular judder). Count whole headset slots instead.
            if (live_config::Get()->GetBool("vr.whole_slot_steps")) {
                const double slot = g_dispMinNext / 1e9;
                double n = std::floor(dispStep / slot + 0.5);
                if (n < 1.0) n = 1.0;
                if (std::fabs(n * slot - dispStep) > 0.0001) ++g_snapped;
                dispStep = n * slot;
            }
            target = g_frameStart + static_cast<int64_t>((dispStep + catchUp) * g_applied * g_freq);
            if (g_ahead > 0) {
                const int64_t minStep = g_freq / 2000;  // 0.5 ms: time must still move
                int64_t take = g_ahead;
                if (target - take < g_frameStart + minStep) take = target - (g_frameStart + minStep);
                if (take < 0) take = 0;
                target -= take;
                g_ahead -= take;
                ++g_owed;
            }
        } else if (g_dispMinNext && g_lastDispNs && g_dispNs == g_lastDispNs &&
                   live_config::Get()->GetBool("vr.display_step_account")) {
            // no new headset moment yet: this frame's step is a guess, owed back later
            g_ahead += target - g_frameStart;
        } else {
            g_ahead = 0;
        }
        ++g_byDisplay[byDisplay ? 1 : 0];
        g_info.byDisplay = byDisplay;
        g_info.dispStepMs = dispStep * 1000.0;
        g_info.dispNs = g_dispNs;
        g_info.lastDispNs = g_lastDispNs;
        g_info.stepMs = static_cast<double>(target - g_frameStart) * 1000.0 / g_freq;
        g_info.aheadMs = static_cast<double>(g_ahead) * 1000.0 / g_freq;
        g_info.applied = g_applied;
        g_lastDispNs = g_dispNs;
        g_info.clamped = target < g_lastOut;
        if (target < g_lastOut) {
            ++g_clamped;
            target = g_lastOut;
        }
        g_hidden += now - target;
        g_frameStart = target;
        g_cap = byDisplay ? target + static_cast<int64_t>(g_dispMinNext / 1e9 * 0.95 * g_applied * g_freq)
                          : target + static_cast<int64_t>((g_stepSec + catchUp) * g_applied * g_freq);
        g_freeze = freeze;
    } else {
        g_lastDispNs = 0;
        g_ahead = 0;
        if (g_cap != INT64_MAX && now < g_lastOut) g_hidden -= g_lastOut - now;  // leaving: no jump back
        g_frameStart = g_qpc.At(real.QuadPart) - g_hidden;
        g_cap = INT64_MAX;
        g_freeze = false;
    }
    {   // what the game sees: shortest/longest time between frame starts, every 10 s
        static int64_t prev = 0, lo = INT64_MAX, hi = 0;
        static int64_t lastLog = 0;
        static unsigned n = 0, nEven = 0;
        if (prev) {
            const int64_t d = g_frameStart - prev;
            if (d < lo) lo = d;
            if (d > hi) hi = d;
            ++n;
            nEven += even ? 1 : 0;
        }
        prev = g_frameStart;
        if (!lastLog) lastLog = real.QuadPart;
        if (real.QuadPart - lastLog > 10 * g_freq && n) {
            LOG_I("time_scale: game frame steps %.2f..%.2f ms over %u frames (%u on the even clock, %u timed by the headset, %u evened to whole headset slots, %u held at the last value, %u gave back a guessed step), held back %.1f ms",
                  lo * 1000.0 / g_freq, hi * 1000.0 / g_freq, n, nEven, g_byDisplay[1], g_snapped, g_clamped, g_owed, g_hidden * 1000.0 / g_freq);
            g_byDisplay[0] = g_byDisplay[1] = 0, g_clamped = 0, g_snapped = 0, g_owed = 0;
            lastLog = real.QuadPart, lo = INT64_MAX, hi = 0, n = 0, nEven = 0;
        }
    }
    static bool logged = false;
    if (even && !logged) {
        logged = true;
        LOG_I("time_scale: even frame clock on while the headset sets the pace (vr.even_frame_clock)");
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void SetHoldScale(double s) { g_hold = s; }
double Applied() { return g_applied; }

int64_t RealQpc() {
    LARGE_INTEGER q;
    if (g_realQpc) g_realQpc(&q);
    else QueryPerformanceCounter(&q);
    return q.QuadPart;
}

uint32_t RealTicks() { return g_realGtc ? g_realGtc() : GetTickCount(); }

}  // namespace lhobvr::time_scale
