#include "diagnostics/slow_frame.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "core/config.h"
#include "diagnostics/log.h"

namespace lhobvr::slow_frame {
namespace {

// While the drawing thread is suspended the helper only reads its registers
// and stack (no allocation, no locks): a suspended thread may hold the heap lock.
struct Sample {
    LONGLONG t;
    uint32_t eip;
    uint32_t caller;  // first return address on the stack inside the game's exe
    uint32_t own;     // first return address inside the mod (its d3d9.dll), if any before that
};
constexpr int kRing = 8192;
Sample g_ring[kRing];
std::atomic<uint32_t> g_written{0};
HANDLE g_target = nullptr;
std::atomic<bool> g_run{false};
uintptr_t g_exeLo = 0, g_exeHi = 0, g_modLo = 0, g_modHi = 0;
bool InMod(uint32_t a) { return a >= g_modLo && a < g_modHi; }
LONGLONG g_lastPresent = 0;
double g_avgMs = 0, g_qpcToMs = 0;
uint64_t g_frames = 0;
DWORD g_minute = 0;
int g_logged = 0;

bool InExe(uint32_t a) { return a >= g_exeLo && a < g_exeHi; }

DWORD WINAPI Sampler(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /*HIGH_RESOLUTION*/, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    while (g_run.load(std::memory_order_relaxed)) {
        LARGE_INTEGER due;
        due.QuadPart = -10000;  // 1 ms
        if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 5);
        else Sleep(1);
        if (!live_config::Get()->GetBool("diagnostics.slow_frame_sampler")) continue;
        if (SuspendThread(g_target) == static_cast<DWORD>(-1)) continue;
        CONTEXT c{};
        c.ContextFlags = CONTEXT_CONTROL;
        uint32_t eip = 0, caller = 0, own = 0;
        if (GetThreadContext(g_target, &c)) {
            eip = c.Eip;
            if (!InExe(eip)) {  // in Windows / the driver / the mod: who in the game called it
                const uint32_t* sp = reinterpret_cast<const uint32_t*>(c.Esp);
                MEMORY_BASIC_INFORMATION mbi{};
                if (VirtualQuery(sp, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT) {
                    const uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
                    for (int i = 0; i < 2048 && reinterpret_cast<uintptr_t>(sp + i + 1) <= end; ++i) {
                        if (!own && InMod(sp[i])) own = sp[i];
                        if (InExe(sp[i])) { caller = sp[i]; break; }
                    }
                }
            }
        }
        ResumeThread(g_target);
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        const uint32_t n = g_written.load(std::memory_order_relaxed);
        g_ring[n % kRing] = Sample{now.QuadPart, eip, caller, InMod(eip) ? eip : own};
        g_written.store(n + 1, std::memory_order_release);
    }
    return 0;
}

void Where(uint32_t a, char* out, size_t len) {
    HMODULE m = nullptr;
    char path[MAX_PATH] = "?";
    if (a && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<LPCSTR>(static_cast<uintptr_t>(a)), &m) && m) {
        GetModuleFileNameA(m, path, MAX_PATH);
        const char* base = strrchr(path, '\\');
        snprintf(out, len, "%s+0x%X", base ? base + 1 : path, a - static_cast<uint32_t>(reinterpret_cast<uintptr_t>(m)));
    } else {
        snprintf(out, len, "0x%08X", a);
    }
}

void Report(double ms, LONGLONG from, LONGLONG to) {
    struct Key { uint32_t eip, caller, own; int n; };
    Key keys[24] = {};
    int nk = 0, total = 0;
    const uint32_t w = g_written.load(std::memory_order_acquire);
    for (uint32_t i = w > kRing ? w - kRing : 0; i < w; ++i) {
        const Sample s = g_ring[i % kRing];
        if (s.t < from || s.t > to) continue;
        ++total;
        // game code: group by 64-byte block; elsewhere: by module (eip) and game caller
        uint32_t e = s.eip;
        if (InExe(e)) e &= ~63u;
        else {
            HMODULE m = nullptr;
            GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(static_cast<uintptr_t>(e)), &m);
            e = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(m));  // module base stands for the module
        }
        int k = 0;
        const uint32_t own = s.own & ~63u;
        while (k < nk && !(keys[k].eip == e && keys[k].caller == s.caller && keys[k].own == own)) ++k;
        if (k == nk) {
            if (nk == 24) continue;
            keys[nk++] = Key{e, s.caller, own, 0};
        }
        ++keys[k].n;
    }
    if (!total) return;
    for (int i = 0; i < nk; ++i)
        for (int j = i + 1; j < nk; ++j)
            if (keys[j].n > keys[i].n) { const Key t = keys[i]; keys[i] = keys[j]; keys[j] = t; }
    char line[1400];
    int len = snprintf(line, sizeof(line), "slow_frame: %.1f ms frame (usual %.1f), %d samples:", ms, g_avgMs, total);
    for (int i = 0; i < nk && i < 6 && len < 1200; ++i) {
        char a[96], b[96];
        Where(keys[i].eip, a, sizeof(a));
        if (InExe(keys[i].eip)) {
            len += snprintf(line + len, sizeof(line) - len, " | %d in %s", keys[i].n, a);
        } else {
            char* plus = strchr(a, '+');
            if (plus) *plus = 0;  // module name only
            Where(keys[i].caller, b, sizeof(b));
            char o[48] = "";
            if (keys[i].own)
                snprintf(o, sizeof(o), " via mod+0x%X", keys[i].own - static_cast<uint32_t>(g_modLo));
            len += snprintf(line + len, sizeof(line) - len, " | %d in %s%s called from %s", keys[i].n,
                            InMod(keys[i].eip) ? "mod" : a, o, keys[i].caller ? b : "?");
        }
    }
    LOG_I("%s", line);
}

}  // namespace

void OnPresent() {
    if (!g_target) {
        if (!live_config::Get()->GetBool("diagnostics.slow_frame_sampler")) return;
        HMODULE exe = GetModuleHandleW(nullptr);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const char*>(exe) + dos->e_lfanew);
        g_exeLo = reinterpret_cast<uintptr_t>(exe);
        g_exeHi = g_exeLo + nt->OptionalHeader.SizeOfImage;
        HMODULE self = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&OnPresent), &self);
        if (self) {
            const auto* sd = reinterpret_cast<const IMAGE_DOS_HEADER*>(self);
            const auto* sn = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const char*>(self) + sd->e_lfanew);
            g_modLo = reinterpret_cast<uintptr_t>(self);
            g_modHi = g_modLo + sn->OptionalHeader.SizeOfImage;
        }
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        g_qpcToMs = 1000.0 / static_cast<double>(f.QuadPart);
        g_target = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                              GetCurrentThreadId());
        if (!g_target) return;
        g_run = true;
        HANDLE h = CreateThread(nullptr, 0, &Sampler, nullptr, 0, nullptr);
        if (h) CloseHandle(h);
        LOG_I("slow_frame: watching the drawing thread every 1 ms (diagnostics.slow_frame_sampler)");
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (g_lastPresent) {
        const double ms = (now.QuadPart - g_lastPresent) * g_qpcToMs;
        ++g_frames;
        if (g_frames > 200 && ms > g_avgMs * 2.5 && ms > 15.0 &&
            live_config::Get()->GetBool("diagnostics.slow_frame_sampler")) {
            const DWORD t = GetTickCount();
            if (t - g_minute > 60000) g_minute = t, g_logged = 0;
            if (g_logged++ < 40) Report(ms, g_lastPresent, now.QuadPart);
        } else {
            g_avgMs = g_avgMs <= 0 ? ms : g_avgMs + (ms - g_avgMs) * 0.05;
        }
    }
    g_lastPresent = now.QuadPart;
}

}  // namespace lhobvr::slow_frame
