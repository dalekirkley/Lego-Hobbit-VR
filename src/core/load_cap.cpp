// perf.no_loading_cap (Harry Potter's BUG-008 fix, The Hobbit's D-019).
// The game's frame limiter (exe+0x152A40, build 475949; found with the sleep
// watch: the only Sleep on the drawing thread, at exe+0x152BD8) aims for
// 10,000 fps - no limit - unless [[exe+0x168E8A4]+0x74] is set, when it
// caps the drawing thread at 60 fps (startup screens and while loading; in
// Harry Potter the same kind of cap ran after loading screens and while
// areas streamed in). In VR every eye is its own game frame, so 60 halves the
// headset's rate. With the flag the jump that picks 60 is made unconditional
// ("jne +0x10" -> "jmp +0x10" at exe+0x152B1F): the limiter keeps its own
// timing and just never sleeps for the cap. Live: switched back on the next
// frame when the flag goes off. The code bytes around it are checked first.
#include "core/load_cap.h"

#include <windows.h>

#include <cstdint>

#include "core/config.h"
#include "core/entry.h"
#include "diagnostics/log.h"

namespace lhobvr::load_cap {
namespace {
constexpr uintptr_t kCheckRva = 0x152B12;
// mov ecx,[obj] / call IsIdle / test al,al / jne +10h / fld [60.0]  (0x100 = any byte)
constexpr uint16_t kSig[19] = {0x8B, 0x0D, 0x100, 0x100, 0x100, 0x100, 0xE8, 0x53, 0x0C, 0xFD,
                               0xFF, 0x84, 0xC0, 0x75, 0x10, 0xD9, 0x05, 0x100, 0x100};
constexpr int kJumpAt = 13;  // the jne
uint8_t* g_jump = nullptr;
bool g_skipping = false;

bool Write(uint8_t v) {
    DWORD old = 0;
    if (!VirtualProtect(g_jump, 1, PAGE_EXECUTE_READWRITE, &old)) return false;
    *g_jump = v;
    VirtualProtect(g_jump, 1, old, &old);
    FlushInstructionCache(GetCurrentProcess(), g_jump, 1);
    return true;
}
}  // namespace

void Install() {
    if (g_jump) return;
    if (!entry::KnownBuild()) {
        LOG_I("load_cap: unknown game build - the game's 60 fps cap is left alone");
        return;
    }
    auto* p = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) + kCheckRva);
    for (int i = 0; i < 19; ++i)
        if (kSig[i] < 0x100 && p[i] != kSig[i]) {
            LOG_W("load_cap: skipped - the frame limiter is not as build 475949 has it (perf.no_loading_cap has no effect)");
            return;
        }
    g_jump = p + kJumpAt;
    LOG_I("load_cap: found the game's 60 fps cap (perf.no_loading_cap, live)");
    OnPresent();
}

void OnPresent() {
    if (!g_jump) return;
    const bool want = live_config::Get()->GetBool("perf.no_loading_cap");
    if (want == g_skipping) return;
    if (!Write(want ? 0xEB : 0x75)) {
        LOG_E("load_cap: could not change the frame limiter");
        g_jump = nullptr;
        return;
    }
    g_skipping = want;
    LOG_I("load_cap: the game's 60 fps cap is %s", want ? "skipped" : "back on");
}

}  // namespace lhobvr::load_cap
