#include "render/ribbons.h"

#include <windows.h>

#include <cstdint>
#include <cstring>

#include "MinHook.h"
#include "core/config.h"
#include "diagnostics/log.h"
#include "render/tabletop.h"
#include "render/view_math.h"

namespace lhobvr::ribbons {
namespace {

// Build 475949, found with a memory watch on the chain's corners, 2026-12-23.
constexpr uintptr_t kRibbonRva = 0xBF2510;
constexpr unsigned char kSig[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x6A, 0xFF, 0x68};
constexpr unsigned char kSig2[] = {0x64, 0xA1, 0, 0, 0, 0, 0x50, 0x81, 0xEC, 0x58, 0x01, 0, 0};  // at +0xD

// 17 values on the stack (cdecl). The first three are matrices: a projection
// (or nothing), the camera's view, the camera's place in the world.
using Ribbon_t = uintptr_t(__cdecl*)(const float*, const float*, const float*, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                                     uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
Ribbon_t g_real = nullptr;

uintptr_t __cdecl HookRibbon(const float* proj, const float* view, const float* world, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f,
                             uintptr_t g, uintptr_t h, uintptr_t i, uintptr_t j, uintptr_t k, uintptr_t l, uintptr_t m, uintptr_t n) {
    alignas(16) float own[16];
    if (view && world && tabletop::FrameEye() >= 0 && live_config::Get()->GetBool("render.chain_follows_eye")) {
        InvertRigid(own, view);
        static bool said = false;
        if (!said) said = true, LOG_I("ribbons: a chain is drawn - brought back with the eye's own camera (render.chain_follows_eye)");
        world = own;
    }
    return g_real(proj, view, world, a, b, c, d, e, f, g, h, i, j, k, l, m, n);
}

}  // namespace

bool Install() {
    unsigned char* target = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr)) + kRibbonRva;
    if (memcmp(target, kSig, sizeof(kSig)) != 0 || memcmp(target + 0xD, kSig2, sizeof(kSig2)) != 0) {
        LOG_W("ribbons: code bytes at exe+0x%X do not match - not hooked", static_cast<unsigned>(kRibbonRva));
        return false;
    }
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&HookRibbon), reinterpret_cast<void**>(&g_real));
    if (st == MH_OK) st = MH_EnableHook(target);
    LOG_I("ribbons: exe+0x%X %s", static_cast<unsigned>(kRibbonRva), st == MH_OK ? "hooked" : "NOT hooked");
    return st == MH_OK;
}

}  // namespace lhobvr::ribbons
