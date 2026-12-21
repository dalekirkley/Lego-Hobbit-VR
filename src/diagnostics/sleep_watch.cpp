// Sleep watch (diagnostics, BUG-008): how long the game's drawing thread
// sleeps per frame (for the missed-frame log), and who calls Sleep there
// (first 24 caller/length pairs). Ported from Harry Potter, where it found
// the game's 60 fps loading cap (load_cap.cpp); here it looks for The
// Hobbit's.
#include "diagnostics/sleep_watch.h"

#include <windows.h>
#include <intrin.h>

#include <cstdint>

#include "MinHook.h"
#include "diagnostics/log.h"

namespace lhobvr::sleep_watch {
namespace {
using Sleep_t = void(WINAPI*)(DWORD);
using SleepEx_t = DWORD(WINAPI*)(DWORD, BOOL);
Sleep_t g_sleep = nullptr;
SleepEx_t g_sleepEx = nullptr;
DWORD g_thread = 0;
double g_qpcToMs = 0.0;
double g_sleptMs = 0.0;  // drawing thread only

void Measure(LARGE_INTEGER t0) {
    LARGE_INTEGER t1;
    QueryPerformanceCounter(&t1);
    g_sleptMs += (t1.QuadPart - t0.QuadPart) * g_qpcToMs;
}
// Who sleeps on the drawing thread, and asking how long (first 24 distinct)
void NoteCaller(void* ret, DWORD ms) {
    static void* seen[24] = {};
    static DWORD seenMs[24] = {};
    for (int i = 0; i < 24; ++i) {
        if (seen[i] == ret && seenMs[i] == ms) return;
        if (!seen[i]) {
            seen[i] = ret, seenMs[i] = ms;
            LOG_I("sleep_watch: the drawing thread sleeps %lu ms, called from exe+0x%X", ms,
                  static_cast<unsigned>(reinterpret_cast<uintptr_t>(ret) - reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))));
            return;
        }
    }
}
void WINAPI HSleep(DWORD ms) {
    if (GetCurrentThreadId() != g_thread) return g_sleep(ms);
    NoteCaller(_ReturnAddress(), ms);
    LARGE_INTEGER t0;
    QueryPerformanceCounter(&t0);
    g_sleep(ms);
    Measure(t0);
}
DWORD WINAPI HSleepEx(DWORD ms, BOOL a) {
    if (GetCurrentThreadId() != g_thread) return g_sleepEx(ms, a);
    NoteCaller(_ReturnAddress(), ms);
    LARGE_INTEGER t0;
    QueryPerformanceCounter(&t0);
    const DWORD r = g_sleepEx(ms, a);
    Measure(t0);
    return r;
}
}  // namespace

void Install() {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpcToMs = 1000.0 / static_cast<double>(f.QuadPart);
    g_thread = GetCurrentThreadId();
    HMODULE k = GetModuleHandleW(L"kernel32.dll");
    int n = 0;
    if (void* p = k ? reinterpret_cast<void*>(GetProcAddress(k, "Sleep")) : nullptr)
        n += MH_CreateHook(p, reinterpret_cast<void*>(&HSleep), reinterpret_cast<void**>(&g_sleep)) == MH_OK &&
             MH_EnableHook(p) == MH_OK;
    if (void* p = k ? reinterpret_cast<void*>(GetProcAddress(k, "SleepEx")) : nullptr)
        n += MH_CreateHook(p, reinterpret_cast<void*>(&HSleepEx), reinterpret_cast<void**>(&g_sleepEx)) == MH_OK &&
             MH_EnableHook(p) == MH_OK;
    LOG_I("sleep_watch: %d of 2 hooks", n);
}

double TakeSleptMs() {
    const double ms = g_sleptMs;
    g_sleptMs = 0.0;
    return ms;
}

}  // namespace lhobvr::sleep_watch
