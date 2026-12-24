#include "diagnostics/watch.h"

#include <windows.h>
#include <tlhelp32.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "diagnostics/log.h"

namespace lhobvr::watch {
namespace {

constexpr int kMaxHits = 64;
struct Hit {
    uint32_t slot;
    uint32_t eip;           // instruction after the write
    uint32_t threadId;
    uint32_t trail[8];      // likely return addresses found on the stack
    uint32_t count;
    uint32_t esi, edi, ecx; // copy routines: source, destination, remaining count
    uint32_t firstDraw;     // draw-call index within the frame at first hit
};

uint32_t (*g_drawCounter)() = nullptr;

Hit g_hits[kMaxHits];
std::atomic<int> g_hitCount{0};
std::atomic<bool> g_active{false};
int g_framesLeft = 0;
uintptr_t g_addrs[4] = {};
const char* g_labels[4] = {};
PVOID g_veh = nullptr;
uintptr_t g_imageBase = 0, g_imageEnd = 0;

bool InImage(uint32_t a) { return a >= g_imageBase && a < g_imageEnd; }

LONG CALLBACK Handler(EXCEPTION_POINTERS* ep) {
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = ep->ContextRecord;
    const DWORD dr6 = c->Dr6;
    if (!(dr6 & 0xF)) return EXCEPTION_CONTINUE_SEARCH;  // not ours (e.g. a real debugger step)
    for (uint32_t slot = 0; slot < 4; ++slot) {
        if (!(dr6 & (1u << slot))) continue;
        const uint32_t eip = c->Eip;
        // De-duplicate by (slot, eip)
        int n = g_hitCount.load();
        bool found = false;
        // De-duplicate by (slot, eip, source) so each distinct copy source is reported.
        for (int i = 0; i < n; ++i)
            if (g_hits[i].slot == slot && g_hits[i].eip == eip && (g_hits[i].esi & ~0xFFFu) == (c->Esi & ~0xFFFu)) {
                ++g_hits[i].count;
                found = true;
                break;
            }
        if (!found && n < kMaxHits) {
            Hit& h = g_hits[n];
            h = {};
            h.slot = slot;
            h.eip = eip;
            h.threadId = GetCurrentThreadId();
            h.count = 1;
            h.esi = c->Esi;
            h.edi = c->Edi;
            h.ecx = c->Ecx;
            h.firstDraw = g_drawCounter ? g_drawCounter() : 0;
            // Scan the top of the stack for values that point into the exe:
            // with frame-pointer omission this is the most reliable trail.
            const uint32_t* sp = reinterpret_cast<const uint32_t*>(c->Esp);
            int t = 0;
            for (int i = 0; i < 256 && t < 8; ++i) {
                uint32_t v = 0;
                if (IsBadReadPtr(sp + i, 4)) break;
                v = sp[i];
                if (InImage(v)) h.trail[t++] = v;
            }
            g_hitCount = n + 1;
        }
    }
    c->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}

// Set/clear the debug registers on every other thread. The calling thread
// is handled by a helper thread (a thread can't reliably set its own DRs).
void ApplyToThreads(bool arm, DWORD skipThread) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te{sizeof(te)};
    const DWORD pid = GetCurrentProcessId();
    int done = 0;
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == skipThread) continue;
        HANDLE th = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE,
                               te.th32ThreadID);
        if (!th) continue;
        if (SuspendThread(th) != static_cast<DWORD>(-1)) {
            CONTEXT c{};
            c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (GetThreadContext(th, &c)) {
                DWORD dr7 = 0;
                if (arm) {
                    DWORD* regs[4] = {&c.Dr0, &c.Dr1, &c.Dr2, &c.Dr3};
                    for (int i = 0; i < 4; ++i) {
                        *regs[i] = static_cast<DWORD>(g_addrs[i]);
                        if (!g_addrs[i]) continue;
                        dr7 |= 1u << (i * 2);              // local enable
                        // R/W = 01: data writes; 11: reads or writes (label starts with "rw")
                        const bool rw = g_labels[i] && g_labels[i][0] == 'r' && g_labels[i][1] == 'w';
                        dr7 |= (rw ? 0x3u : 0x1u) << (16 + i * 4);
                        dr7 |= 0x3u << (18 + i * 4);       // LEN = 11: 4 bytes
                    }
                } else {
                    c.Dr0 = c.Dr1 = c.Dr2 = c.Dr3 = 0;
                }
                c.Dr7 = dr7;
                c.Dr6 = 0;
                if (SetThreadContext(th, &c)) ++done;
            }
            ResumeThread(th);
        }
        CloseHandle(th);
    }
    CloseHandle(snap);
    LOG_I("watch: %s debug registers on %d thread(s)", arm ? "armed" : "cleared", done);
}

struct ApplyArgs {
    bool arm;
};

DWORD WINAPI ApplyThread(LPVOID p) {
    // Runs on its own thread so it can also reach the caller's thread.
    ApplyToThreads(static_cast<ApplyArgs*>(p)->arm, GetCurrentThreadId());
    return 0;
}

void ApplyEverywhere(bool arm) {
    ApplyArgs args{arm};
    HANDLE t = CreateThread(nullptr, 0, ApplyThread, &args, 0, nullptr);
    if (t) {
        WaitForSingleObject(t, 5000);
        CloseHandle(t);
    }
}

void Report() {
    const int n = g_hitCount.load();
    LOG_I("watch: %d unique writer(s)", n);
    for (int i = 0; i < n; ++i) {
        const Hit& h = g_hits[i];
        char trail[160] = "";
        size_t used = 0;
        for (uint32_t a : h.trail)
            if (a) used += snprintf(trail + used, sizeof(trail) - used, " 0x%08X", a);
        LOG_I("watch: %s written by eip=0x%08X x%u draw#%u esi=0x%08X edi=0x%08X ecx=%u trail:%s",
              g_labels[h.slot] ? g_labels[h.slot] : "?", h.eip, h.count, h.firstDraw, h.esi, h.edi, h.ecx, trail);
    }
}

}  // namespace

void SetDrawCounter(uint32_t (*fn)()) { g_drawCounter = fn; }

void Arm(const uintptr_t addrs[4], const char* const labels[4], int frames) {
    if (g_active) return;
    const auto mod = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(mod);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(mod + dos->e_lfanew);
    g_imageBase = mod;
    g_imageEnd = mod + nt->OptionalHeader.SizeOfImage;
    for (int i = 0; i < 4; ++i) {
        g_addrs[i] = addrs[i];
        g_labels[i] = labels[i];
    }
    g_hitCount = 0;
    if (!g_veh) g_veh = AddVectoredExceptionHandler(1, Handler);
    g_framesLeft = frames;
    g_active = true;
    ApplyEverywhere(true);
    for (int i = 0; i < 4; ++i)
        if (addrs[i]) LOG_I("watch: DR%d = 0x%08X (%s) for %d frames", i, static_cast<unsigned>(addrs[i]), labels[i], frames);
}

void OnPresent() {
    if (!g_active || --g_framesLeft > 0) return;
    ApplyEverywhere(false);
    g_active = false;
    Report();
}

bool Active() { return g_active; }

}  // namespace lhobvr::watch
