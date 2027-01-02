#include "render/camera_hook.h"
#include "render/lens_table.h"

#include <windows.h>

#include <MinHook.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <intrin.h>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/settle.h"
#include "core/config.h"
#include "core/entry.h"
#include "core/time_scale.h"
#include "diagnostics/log.h"
#include "render/tabletop.h"
#include "render/viewports.h"
#include "render/view_math.h"

namespace lhobvr::camera_hook {
namespace {

// Build 475949. The game loads at a moving address (ASLR), so this is an
// offset from the exe's base. The code bytes are checked before hooking, so a
// different build can never be patched.
constexpr uintptr_t kBuildViewRva = 0x112170;
constexpr unsigned char kBuildViewSig[] = {0x83, 0xEC, 0x0C, 0x8B, 0x4C, 0x24, 0x14, 0xD9,
                                           0x41, 0x30, 0x8B, 0x44, 0x24, 0x10, 0xD9, 0xE0};

// BuildView is also used as a general "invert this matrix" (about 46 calls a
// frame from exe+0x182DF0, in place: lights and effects far from the player).
// Camera records are built from one place: the call that returns to
// exe+0x1AA918 (out = record + 0x40). Only those are scene or HUD cameras.
// Found by camdump in Lake-town gameplay, 2026-12-20.
constexpr uintptr_t kCameraCallerRva = 0x1AA918;
constexpr uintptr_t kTargetCallerRva = 0x2A8EA8;  // camera look-at point (recon)

using BuildView_t = void(__cdecl*)(float* outView, const float* cameraWorld);
BuildView_t g_real = nullptr;
bool g_installed = false;
uintptr_t g_base = 0;

// Per-frame counters (BuildView may run on another thread than Present; the
// counts are for logs only, so small races do not matter).
std::atomic<unsigned> g_calls{0}, g_callsLast{0};
std::atomic<unsigned> g_camCount{0}, g_camCountLast{0};
std::atomic<unsigned> g_stableCalls{0}, g_stableRecords{0}, g_stableObjects{0};
std::atomic<unsigned> g_presentNo{0}, g_targetFrame{0};  // frame counter; frame the character's camera target was last built
float g_usedFov = 0.0f, g_usedHw = 0.0f;  // the main camera's lens as last drawn (the headset's in VR)
const float* g_cams[16] = {};
std::atomic<unsigned> g_raised{0}, g_raisedLast{0};
std::atomic<unsigned> g_camCalls{0}, g_camCallsLast{0};  // calls that build a camera record

SRWLOCK g_mainLock = SRWLOCK_INIT;
bool g_haveMainThis = false, g_haveMainLast = false;
float g_mainThis[16], g_mainLast[16];
const float* g_mainRecThis = nullptr;
const float* g_mainRecLast = nullptr;
bool g_haveTarget = false;
float g_target[16];

float g_raise = 0.0f;  // camera.debug_raise, read once per frame

// Stage 2: the lens inputs in a camera record. Right after BuildView the game
// builds the record's projection (+0x100) from them (exe+0x1AA918 onwards):
// +0x340 vertical FOV (radians, 0.75 in gameplay), +0x348 height/width
// (0.5625), +0x34C near, +0x350 far. Read from the running game, 2026-12-20.
constexpr int kFovIdx = 0x340 / 4, kHwIdx = 0x348 / 4;

// Per record: the lens the game gave it and the one we last put in, so the
// game's own lens comes back when 3D stops (the record may not be refilled).
using LensSlot = lens_table::Slot;
lens_table::Table g_lens;
std::atomic<bool> g_lensReuse{true};         // camera.lens_table_reuse (BUG-036)
float g_headFov = 0.0f, g_headHw = 0.0f;  // the headset lens last put in
bool g_headKeepsFov = false;               // only its shape was put in (play.cinema_wide)
SRWLOCK g_lensLock = SRWLOCK_INIT;
float g_gameFovMain = 0.0f, g_gameHwMain = 0.0f;  // the main record's own lens

// want: put fov/hw in; otherwise put the game's own back if ours is there.
void ApplyLens(float* rec, bool want, float fov, float hw, bool isMain) {
    AcquireSRWLockExclusive(&g_lensLock);
    __try {
        LensSlot* s = g_lens.Find(rec, g_presentNo.load(), g_lensReuse.load());
        if (s) {
            const float cf = rec[kFovIdx], ch = rec[kHwIdx];
            const bool ours = s->ourFov != 0.0f && cf == s->ourFov && ch == s->ourHw;
            if (!ours) {  // the game (re)set it
                const bool oursHw = s->ourHw != 0.0f && ch == s->ourHw && s->gameHw > 0.0f && g_headKeepsFov;  // only the angle is new (a zoom)
                s->gameFov = cf;
                if (!oursHw) s->gameHw = ch;
                // a record copied from the scene's holds the headset's lens (at the pause menu only its angle)
                if (g_lensReuse.load() && cf == g_headFov)
                    s->gameFov = lens_table::GameValue(cf, g_headFov, g_gameFovMain), s->gameHw = lens_table::GameValue(ch, g_headHw, g_gameHwMain);
            }
            if (isMain) g_gameFovMain = s->gameFov, g_gameHwMain = s->gameHw;
            // only lenses like the scene's (a narrow or odd one is something else)
            const bool sceneLike = s->gameFov > 0.2f && s->gameFov < 2.0f && s->gameHw > 0.2f && s->gameHw < 2.0f;
            // fov 0 (play.cinema_wide): only the shape, and only where it is the picture's
            const bool keepFov = want && fov == 0.0f;
            if (keepFov) fov = s->gameFov, want = std::fabs(s->gameHw - g_gameHwMain) < 0.02f;
            if (want && sceneLike) {
                g_headKeepsFov = keepFov;
                rec[kFovIdx] = fov, rec[kHwIdx] = hw;
                s->ourFov = fov, s->ourHw = hw;
                g_headFov = fov, g_headHw = hw;
            } else if (ours) {
                rec[kFovIdx] = s->gameFov, rec[kHwIdx] = s->gameHw;
                s->ourFov = s->ourHw = 0.0f;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    ReleaseSRWLockExclusive(&g_lensLock);
}

std::atomic<unsigned> g_eyeCams{0}, g_eyeCamsLast{0};  // records given an eye camera
std::atomic<DWORD> g_presentThread{0};                 // thread that presents pictures
std::atomic<unsigned> g_ownCamFrame{0};                // last frame with a camera built on that thread
std::atomic<bool> g_ignoreOtherThreads{true};          // camera.ignore_other_threads
std::atomic<unsigned> g_strayCams{0};
std::atomic<DWORD> g_camThread{0};                     // thread that builds camera records

void NoteCamera(const float* cam) {
    const unsigned n = g_camCount.load();
    for (unsigned i = 0; i < n && i < 16; ++i)
        if (g_cams[i] == cam) return;
    if (n < 16) g_cams[n] = cam;
    g_camCount = n + 1;
}

// One-frame dump, armed by the trigger file lhobvr_camdump in the game folder:
// every BuildView call of the next frame (who called, camera, position, axes).
struct DumpEntry {
    uintptr_t caller;
    const float* cam;
    float* out;
    float world[16];
    float lens[8];  // camera record +0x40..+0x5C (if this is a camera record)
};
std::atomic<bool> g_dumpArmed{false}, g_dumpActive{false};
DumpEntry g_dump[64];
std::atomic<unsigned> g_dumpCount{0};

// Every 10 s: the game's main camera and the eye camera the view made from it.
__declspec(noinline) void LogEyeCamera(const float* g, const float* e) {
    static DWORD last = 0;
    const DWORD now = GetTickCount();
    if (now - last < 10000) return;
    last = now;
    LOG_I("camera_hook: eye camera at (%.2f %.2f %.2f) fwd (%.2f %.2f %.2f) up (%.2f %.2f %.2f) | game camera at (%.2f %.2f %.2f) fwd (%.2f %.2f %.2f) up (%.2f %.2f %.2f)",
          e[12], e[13], e[14], e[8], e[9], e[10], e[4], e[5], e[6], g[12], g[13], g[14], g[8], g[9], g[10], g[4], g[5], g[6]);
}

// vr.headset_lens: the lens for this headset eye (kept apart from the hook,
// which uses __try and so cannot hold objects with destructors)
__declspec(noinline) bool HeadsetLens(float& fov, float& hw) {
    return tabletop::Lens(fov, hw) && live_config::Get()->GetBool("vr.headset_lens") && std::isfinite(fov) &&
           std::isfinite(hw);
}

// hud.dial_steady (BUG-024): three camera records belong to the HUD's 3D icons,
// not to the scene: the one that works out where the character dial goes, the one
// that draws the dial, and the one that draws the hearts and portrait. Nothing in
// the records tells them apart, so they are known by the code that asks for them
// (found by leaving one record at a time alone and watching the HUD picture).
constexpr uintptr_t kIconCallers[3] = {0x5010C8, 0xB9536B, 0xA8638D};
const char* const kIconNames[3] = {"character dial, place", "character dial", "hearts and portrait"};
std::atomic<bool> g_dialSteady{true};
unsigned g_iconSeen[3] = {};

// sp: the hook's return address on the stack. The askers sit within the first frames above it.
float g_iconWorld[16];     // the hearts' camera as the game made it (under g_mainLock)...
unsigned g_iconFrame = 0;  // ...and the picture it was made for
bool IconCamera(const uintptr_t* sp, const float* world) {
    int which = -1, at = 0;
    __try {
        for (int i = 1; i < 400 && which < 0; ++i)
            for (int k = 0; k < 3; ++k)
                if (sp[i] == g_base + kIconCallers[k]) which = k, at = i;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (which < 0) return false;
    if (which == 2) {
        AcquireSRWLockExclusive(&g_mainLock);
        memcpy(g_iconWorld, world, sizeof(g_iconWorld));
        g_iconFrame = g_presentNo.load();
        ReleaseSRWLockExclusive(&g_mainLock);
    }
    if (g_iconSeen[which]++ == 0)
        LOG_I("camera_hook: HUD icon camera found (%s, stack +%d) - it keeps the game's view and lens (hud.dial_steady)", kIconNames[which], at);
    return true;
}

// These records are copied from the scene's after it was given the headset's
// lens, so the game's own lens has to be put back (the dial came out squashed).
void GameLensBack(float* rec) {
    AcquireSRWLockShared(&g_lensLock);
    const float fov = g_gameFovMain, hw = g_gameHwMain, headFov = g_headFov, headHw = g_headHw;
    ReleaseSRWLockShared(&g_lensLock);
    if (!(fov > 0.2f && fov < 2.0f && hw > 0.2f && hw < 2.0f)) return;
    __try {
        if (g_lensReuse.load())
            rec[kFovIdx] = lens_table::GameValue(rec[kFovIdx], headFov, fov), rec[kHwIdx] = lens_table::GameValue(rec[kHwIdx], headHw, hw);
        else if (rec[kFovIdx] == g_usedFov && rec[kHwIdx] == g_usedHw)
            rec[kFovIdx] = fov, rec[kHwIdx] = hw;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void __cdecl HookBuildView(float* outView, const float* cameraWorld) {
    ++g_calls;
    NoteCamera(cameraWorld);
    float world[16];
    memcpy(world, cameraWorld, sizeof(world));

    if (g_dumpActive.load() && reinterpret_cast<uintptr_t>(_ReturnAddress()) == g_base + kCameraCallerRva) {
        const unsigned i = g_dumpCount.fetch_add(1);
        if (i < 64) {
            DumpEntry& e = g_dump[i];
            e.caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
            e.cam = cameraWorld;
            e.out = outView;
            memcpy(e.world, world, sizeof(world));
            __try {
                memcpy(e.lens, cameraWorld + 0x338 / 4, sizeof(e.lens));
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                memset(e.lens, 0, sizeof(e.lens));
            }
        }
    }

    const bool isCamera = reinterpret_cast<uintptr_t>(_ReturnAddress()) == g_base + kCameraCallerRva;
    if (!isCamera) {
        if (reinterpret_cast<uintptr_t>(_ReturnAddress()) == g_base + kTargetCallerRva) {
            AcquireSRWLockExclusive(&g_mainLock);
            memcpy(g_target, world, sizeof(world));
            g_haveTarget = true;
            g_targetFrame = g_presentNo.load();
            ReleaseSRWLockExclusive(&g_mainLock);
        }
        g_real(outView, cameraWorld);
        return;
    }
    // BUG-020: while loading, the game builds a camera on another thread; as the
    // frame's first one it became the player's camera for a single picture. (With
    // the game's drawing thread on, no camera is built on the presenting thread
    // and nothing is ignored.)
    const DWORD self = GetCurrentThreadId();
    if (self == g_presentThread.load()) {
        g_ownCamFrame = g_presentNo.load();
    } else if (g_ignoreOtherThreads.load() && g_ownCamFrame.load() != 0 && g_presentNo.load() - g_ownCamFrame.load() < 120) {
        ++g_strayCams;
        g_real(outView, cameraWorld);
        return;
    }
    ++g_camCalls;
    g_camThread = self;
    const bool hud = IsHudCamera(world);
    float mainNow[16];
    bool isMain = false;
    if (!hud) {
        AcquireSRWLockExclusive(&g_mainLock);
        if (!g_haveMainThis) {
            memcpy(g_mainThis, world, sizeof(world));
            g_mainRecThis = cameraWorld;
            g_haveMainThis = true;
            isMain = true;
        }
        memcpy(mainNow, g_mainThis, sizeof(mainNow));
        ReleaseSRWLockExclusive(&g_mainLock);
    }

    // Harry Potter's views (features.tabletop): this frame is for one headset
    // eye. Scene records get the view's camera (tabletop::Replace keeps another
    // pass's offset from the main camera) and the headset's lens; HUD records
    // are left alone.
    if (!hud) {
        float fov = 0.0f, hw = 0.0f;
        if (!isMain && g_dialSteady.load() && IconCamera(reinterpret_cast<const uintptr_t*>(_AddressOfReturnAddress()), world)) {
            GameLensBack(const_cast<float*>(cameraWorld));
            g_real(outView, world);
            return;
        }
        const bool lens = HeadsetLens(fov, hw);
        ApplyLens(const_cast<float*>(cameraWorld), lens, fov, hw, isMain);
        if (isMain) g_usedFov = cameraWorld[kFovIdx], g_usedHw = cameraWorld[kHwIdx];
        if (tabletop::Active()) {
            float use[16];
            tabletop::Replace(world, mainNow, use);
            ++g_eyeCams;
            if (isMain) LogEyeCamera(world, use);
            g_real(outView, use);
            return;
        }
    }

    if (!hud && g_raise != 0.0f) {
        // Lift the camera straight up (world +Y) by building the view from a
        // moved copy; the game's own camera object is left untouched.
        world[13] += g_raise;
        ++g_raised;
        g_real(outView, world);
        return;
    }
    g_real(outView, cameraWorld);
}

void LogDump() {
    const unsigned n = g_dumpCount.load() < 64 ? g_dumpCount.load() : 64;
    LOG_I("camdump: %u BuildView calls in one frame (%u total incl. overflow)", n, g_dumpCount.load());
    for (unsigned i = 0; i < n; ++i) {
        const DumpEntry& e = g_dump[i];
        const float* w = e.world;
        LOG_I("camdump %2u caller=exe+0x%06X cam=%p out=%p hud=%d pos=(%.3f %.3f %.3f) right=(%.3f %.3f %.3f) "
              "up=(%.3f %.3f %.3f) fwd=(%.3f %.3f %.3f)",
              i, static_cast<unsigned>(e.caller - g_base), e.cam, e.out, IsHudCamera(w) ? 1 : 0, w[12], w[13], w[14],
              w[0], w[1], w[2], w[4], w[5], w[6], w[8], w[9], w[10]);
        if (e.caller - g_base == kCameraCallerRva)
            LOG_I("camdump %2u lens +338..+354: %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f", i, e.lens[0], e.lens[1], e.lens[2],
                  e.lens[3], e.lens[4], e.lens[5], e.lens[6], e.lens[7]);
    }
}

// Separate function: __try cannot sit in one that has C++ objects to unwind.
void LogRecord(const float* rec) {
    float f[128];
    __try {
        memcpy(f, rec + 0x80 / 4, sizeof(f));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOG_I("camrec: not readable");
        return;
    }
    for (int i = 0; i < 128; i += 8)
        LOG_I("camrec +%03X: %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f", 0x80 + i * 4, f[i], f[i + 1], f[i + 2], f[i + 3],
              f[i + 4], f[i + 5], f[i + 6], f[i + 7]);
}

}  // namespace

void DumpNextFrame() { g_dumpArmed = true; }

bool Install() {
    if (g_installed) return true;
    const auto cfg = live_config::Get();
    if (!cfg->GetBool("features.camera_hook")) {
        LOG_I("camera_hook: off (features.camera_hook = false)");
        return false;
    }
    if (!entry::KnownBuild()) {
        LOG_I("camera_hook: skipped (unknown game version, already warned about at start)");
        return false;
    }
    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    void* target = reinterpret_cast<void*>(g_base + kBuildViewRva);
    // The camera call site must be a direct call to BuildView (E8 rel32).
    const unsigned char* site = reinterpret_cast<const unsigned char*>(g_base + kCameraCallerRva - 5);
    const bool siteOk = site[0] == 0xE8 && reinterpret_cast<uintptr_t>(site + 5) + *reinterpret_cast<const int32_t*>(site + 1) ==
                                               g_base + kBuildViewRva;
    if (!siteOk) {
        LOG_W("camera_hook: camera call site exe+0x%X is not a call to BuildView - not hooked",
              static_cast<unsigned>(kCameraCallerRva - 5));
        return false;
    }
    if (memcmp(target, kBuildViewSig, sizeof(kBuildViewSig)) != 0) {
        LOG_W("camera_hook: code bytes at exe+0x%X do not match - not hooked", static_cast<unsigned>(kBuildViewRva));
        return false;
    }
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&HookBuildView), reinterpret_cast<void**>(&g_real));
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        LOG_W("camera_hook: MinHook failed (%d) - not hooked", static_cast<int>(st));
        return false;
    }
    g_installed = true;
    LOG_I("camera_hook: BuildView hooked at exe+0x%X (exe base %p)", static_cast<unsigned>(kBuildViewRva),
          reinterpret_cast<void*>(g_base));
    return true;
}

bool Installed() { return g_installed; }
unsigned CallsLastFrame() { return g_callsLast.load(); }

// ---- Scene detection for Harry Potter's views, with The Hobbit's own
// fingerprints (2026-12-20, test game): camera records per frame are 15 on the
// logos, 17 in the intro, 19 in the pause menu, 22-28 in cutscenes, gameplay
// and the main menu. Cutscenes letterbox the picture (black bars), gameplay
// and menus never do. The front end (logos to the first time you play) has no
// active character yet.
bool UsedLens(float& fovV, float& hOverW) {
    if (!(g_usedFov > 0.0f && g_usedHw > 0.0f)) return false;
    fovV = g_usedFov, hOverW = g_usedHw;
    return true;
}
unsigned StableCameras() { return g_stableRecords.load(); }
unsigned StableCalls() { return g_stableCalls.load(); }
bool Letterboxed() {
    // Real cutscene bars are centred (equal top and bottom). In play the game
    // sometimes sets a full-width viewport anchored to the bottom with a
    // changing height (y + h = picture height, PLAYTEST-2D 13:17): not bars.
    unsigned x = 0, y = 0, w = 0, h = 0;
    if (!viewports::Picture(x, y, w, h) || y == 0) return false;
    const unsigned full = y * 2 + h;  // the picture height if the bars are centred
    unsigned bbW = 0, bbH = 0;
    if (!viewports::BackBuffer(bbW, bbH)) return true;
    return full + 8 >= bbH && full <= bbH + 8;
}
// The Hobbit draws its cutscene bars itself (every viewport stays full size in
// VR, measured 2026-12-20), and the lens keeps 16:9, so the letterbox check
// alone misses them. Measured: story cutscene = no character camera target and
// 22 camera records (main menu 27, logos 15, intro 17, pause 19 with a target,
// play 24-28 with a target). Assumed for later cutscenes: 20-26 records.
bool RawCutscene() {
    const unsigned r = g_stableRecords.load();
    return Letterboxed() || (FrontEnd() && r >= 20 && r <= 26);
}
// table.cutscene_settle_s (BUG-012): in play the raw test above flickered for
// 10-50 ms at a time (480 times in 5 minutes, PLAYTEST-2C), each time putting
// up the flat screen. The answer only changes once the raw test has held for
// the settle time; OnPresent updates it once per frame.
std::atomic<bool> g_cutStable{false};
bool InCutscene() { return g_cutStable.load(); }
// cutscene.bars_detect (BUG-033): the game's own cinema bars mean a cutscene, at
// once: no settle time, and it also holds for short scenes inside a level.
std::atomic<int> g_barsAge{1000};  // pictures since the bars were last drawn
void NoteCinemaBars() { g_barsAge = 0; }
void UpdateCutscene() {
    static bool raw = false;
    static uint32_t since = 0;
    const bool bars = g_barsAge.fetch_add(1) < 3 && !InIntro();
    if (g_barsAge.load() > 1000) g_barsAge = 1000;
    const bool now = bars || RawCutscene();
    const uint32_t t = time_scale::RealTicks();
    if (now != raw) raw = now, since = t;
    const double settle = live_config::Get()->GetFloat("table.cutscene_settle_s");
    if (raw != g_cutStable.load() && (bars || settle <= 0.0 || t - since >= static_cast<uint32_t>(settle * 1000.0))) {
        g_cutStable = raw;
        unsigned x = 0, y = 0, w = 0, h = 0;
        viewports::Picture(x, y, w, h);
        LOG_I("camera_hook: cutscene %s (cinema bars %s; letterbox %s: picture %ux%u at y=%u; front end %s; %u camera records; held %u ms)",
              raw ? "starts" : "ends", bars ? "yes" : "no", Letterboxed() ? "yes" : "no", w, h, y, FrontEnd() ? "yes" : "no",
              g_stableRecords.load(), static_cast<unsigned>(t - since));
    }
}
bool InLevelCutscene() { return false; }  // Harry Potter's in-level events: covered by the letterbox here
bool InCauldron() { return false; }       // Harry Potter's loading screen only
bool InIntro() {
    // logos and intro until the game shows the main menu (27 records) - after
    // that only a pause or a menu reads as "not playing"
    static bool over = false;
    if (!over && g_stableRecords.load() >= 22) over = true;
    return !over;
}
bool FrontEnd() {
    // the game builds its camera target (the active character) every frame
    // while a level is loaded; none for 30 frames: logos, title, main menu
    return !g_haveTarget || g_presentNo.load() - g_targetFrame.load() > 30;
}
bool CharacterPos(float out[3]) {
    if (FrontEnd()) return false;
    float p[3];
    __try {
        memcpy(p, reinterpret_cast<const void*>(g_base + 0x10C2310), sizeof(p));  // kCharacterPosRva
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    for (float v : p)
        if (!(v == v) || v > 1e6f || v < -1e6f) return false;
    if (p[0] == 0.0f && p[1] == 0.0f && p[2] == 0.0f) return false;
    memcpy(out, p, sizeof(p));
    return true;
}
bool NonInteractive() {
    const unsigned r = g_stableRecords.load();
    return (r != 0 && r <= 19) || FrontEnd();
}
// The game's map screen, a cHubMap object per player (BUG-021). The shared map
// data (cHubMapShared, pointer at exe+0x167BC20) holds them at +0x1850/+0x1854;
// +0xBC is 1 while that map is open. Found by comparing memory with the map open
// and closed, 2026-12-22. The class pointer is checked before it is believed.
bool MapOpen() {
    if (!g_base || !entry::KnownBuild()) return false;
    __try {
        const uintptr_t shared = *reinterpret_cast<const uintptr_t*>(g_base + 0x167BC20);
        if (!shared || *reinterpret_cast<const uintptr_t*>(shared) != g_base + 0xE33B2C) return false;
        for (int i = 0; i < 2; ++i) {
            const uintptr_t map = *reinterpret_cast<const uintptr_t*>(shared + 0x1850 + 4 * i);
            if (map && *reinterpret_cast<const uintptr_t*>(map) == g_base + 0xE227D4 &&
                *reinterpret_cast<const int*>(map + 0xBC) == 1)
                return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}
unsigned CamerasLastFrame() { return g_camCountLast.load(); }

bool MainCameraWorld(float out[16]) {
    AcquireSRWLockShared(&g_mainLock);
    const bool ok = g_haveMainLast;
    if (ok) memcpy(out, g_mainLast, sizeof(g_mainLast));
    ReleaseSRWLockShared(&g_mainLock);
    return ok;
}

bool IconCameraWorld(float out[16]) {
    AcquireSRWLockShared(&g_mainLock);
    const bool ok = g_iconFrame != 0 && g_presentNo.load() - g_iconFrame < 4;
    if (ok) memcpy(out, g_iconWorld, sizeof(g_iconWorld));
    ReleaseSRWLockShared(&g_mainLock);
    return ok;
}

bool GameLens(float& fovV, float& hOverW) {
    AcquireSRWLockShared(&g_lensLock);
    fovV = g_gameFovMain, hOverW = g_gameHwMain;
    ReleaseSRWLockShared(&g_lensLock);
    return fovV > 0.0f && hOverW > 0.0f;
}

unsigned EyeCamerasLastFrame() { return g_eyeCamsLast.load(); }
unsigned CameraThread() { return g_camThread.load(); }

bool MainCameraDepth(float& a, float& e) {
    AcquireSRWLockShared(&g_mainLock);
    const float* rec = g_haveMainLast ? g_mainRecLast : nullptr;
    ReleaseSRWLockShared(&g_mainLock);
    if (!rec) return false;
    float m11 = 0;
    __try {
        a = rec[0x100 / 4 + 10];
        e = rec[0x100 / 4 + 14];
        m11 = rec[0x100 / 4 + 11];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return m11 > 0.99f && m11 < 1.01f && a > 0.9f && a < 1.5f && e < -1e-5f && e > -100.0f;
}

bool MainCameraLens(float& fovV, float& hOverW) {
    AcquireSRWLockShared(&g_mainLock);
    const float* rec = g_haveMainLast ? g_mainRecLast : nullptr;
    ReleaseSRWLockShared(&g_mainLock);
    if (!rec) return false;
    // Record layout (build 475949, camdump 2026-12-20): +0x00 world, +0x40 view
    // (BuildView's out), +0x80/+0xC0 view x projection, +0x100/+0x140 projection
    // (D3D left-handed: [0] = x scale, [5] = y scale, [11] = 1).
    float m0 = 0, m5 = 0, m11 = 0;
    __try {
        m0 = rec[0x100 / 4 + 0];
        m5 = rec[0x100 / 4 + 5];
        m11 = rec[0x100 / 4 + 11];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!(m0 > 0.05f && m5 > 0.05f && m11 > 0.99f && m11 < 1.01f)) return false;
    fovV = 2.0f * std::atan(1.0f / m5);
    hOverW = m0 / m5;
    return true;
}

bool TargetWorld(float out[16]) {
    AcquireSRWLockShared(&g_mainLock);
    const bool ok = g_haveTarget;
    if (ok) memcpy(out, g_target, sizeof(g_target));
    ReleaseSRWLockShared(&g_mainLock);
    return ok;
}

// BUG-003: how evenly the game moves its camera from one shown picture to the
// next. While walking at a steady pace, each step should be about the same; a
// stall (no movement between two moving pictures) or a double step is visible
// judder even when every screen refresh gets a picture.
struct Steps {
    bool havePrev = false, prevMoving = false;
    float prev[3] = {};
    float prevStep = 0;
    unsigned moving = 0, stalls = 0, jumps = 0;
    void Add(const float* p) {
        const float d[3] = {p[0] - prev[0], p[1] - prev[1], p[2] - prev[2]};
        const float step = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (havePrev) {
            const bool mv = step > 0.0005f;
            if (mv) {
                ++moving;
                if (prevMoving && prevStep > 0.002f && (step > 1.7f * prevStep || step < prevStep / 1.7f)) ++jumps;
            } else if (prevMoving) {
                ++stalls;
            }
            prevMoving = mv;
            prevStep = step;
        }
        memcpy(prev, p, sizeof(prev));
        havePrev = true;
    }
    void Reset() { moving = stalls = jumps = 0; }
};
Steps g_charSteps;
constexpr uintptr_t kCharacterPosRva = 0x10C2310;  // active character's feet (TARGET_PROFILE)

struct Motion {
    bool havePrev = false, prevMoving = false;
    float prev[3] = {};
    float prevStep = 0;
    unsigned frames = 0, moving = 0, stalls = 0, jumps = 0;
    double sum = 0, sumSq = 0;
} g_motion;

void NoteMotion() {
    float m[16];
    Motion& s = g_motion;
    ++s.frames;
    if (MainCameraWorld(m)) {
        const float d[3] = {m[12] - s.prev[0], m[13] - s.prev[1], m[14] - s.prev[2]};
        const float step = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (s.havePrev) {
            const bool moving = step > 0.0005f;
            if (moving) {
                ++s.moving;
                s.sum += step;
                s.sumSq += static_cast<double>(step) * step;
                if (s.prevMoving && s.prevStep > 0.002f && (step > 1.7f * s.prevStep || step < s.prevStep / 1.7f)) ++s.jumps;
            } else if (s.prevMoving) {
                ++s.stalls;  // counted as a stall if the camera was moving the picture before
            }
            s.prevMoving = moving;
            s.prevStep = step;
        }
        memcpy(s.prev, m + 12, sizeof(s.prev));
        s.havePrev = true;
    }
    g_charSteps.Add(reinterpret_cast<const float*>(g_base + kCharacterPosRva));
    if (s.frames >= 300) {
        if (live_config::Get()->GetBool("diagnostics.frame_stats") && (s.moving > 30 || g_charSteps.moving > 30)) {
            const double avg = s.moving ? s.sum / s.moving : 0.0;
            const double var = s.sumSq / s.moving - avg * avg;
            LOG_I("motion: %u of %u pictures moved the camera; stalls %u, uneven steps %u; step avg %.4f spread %.0f%% | "
                  "character: moved %u, stalls %u, uneven steps %u",
                  s.moving, s.frames, s.stalls, s.jumps, avg, avg > 0 ? 100.0 * std::sqrt(var > 0 ? var : 0) / avg : 0.0,
                  g_charSteps.moving, g_charSteps.stalls, g_charSteps.jumps);
        }
        s.frames = s.moving = s.stalls = s.jumps = 0;
        g_charSteps.Reset();
        s.sum = s.sumSq = 0;
    }
}

void OnPresent() {
    if (!g_installed) return;
    ++g_presentNo;
    g_presentThread = GetCurrentThreadId();
    g_ignoreOtherThreads = live_config::Get()->GetBool("camera.ignore_other_threads");
    g_dialSteady = live_config::Get()->GetBool("hud.dial_steady");
    g_lensReuse = live_config::Get()->GetBool("camera.lens_table_reuse");
    if (const unsigned stray = g_strayCams.exchange(0)) {
        static unsigned logged = 0;
        if (logged++ < 40) LOG_I("camera_hook: ignored %u camera(s) built in the background (camera.ignore_other_threads)", stray);
    }
    UpdateCutscene();
    {  // the game's own lens for its main camera, whenever its shape changes (cutscene detection)
        static float lastHw = -1.0f, lastFov = -1.0f;
        float f = 0.0f, hw = 0.0f;
        if (GameLens(f, hw) && (std::fabs(hw - lastHw) > 0.01f || std::fabs(f - lastFov) > 0.05f)) {
            LOG_I("camera_hook: game lens fov %.3f h/w %.3f (%u camera records)", f, hw, g_stableRecords.load());
            lastHw = hw, lastFov = f;
        }
    }
    const auto cfg = live_config::Get();
    const float raise = static_cast<float>(cfg->GetFloat("camera.debug_raise"));
    if (raise != g_raise) LOG_I("camera: debug_raise %.2f -> %.2f", g_raise, raise);
    g_raise = raise;

    g_callsLast = g_calls.exchange(0);
    g_camCountLast = g_camCount.exchange(0);
    g_raisedLast = g_raised.exchange(0);
    g_camCallsLast = g_camCalls.exchange(0);
    g_eyeCamsLast = g_eyeCams.exchange(0);
    AcquireSRWLockExclusive(&g_mainLock);
    g_haveMainLast = g_haveMainThis;
    if (g_haveMainThis) memcpy(g_mainLast, g_mainThis, sizeof(g_mainThis));
    g_haveMainThis = false;
    g_mainRecLast = g_mainRecThis;
    ReleaseSRWLockExclusive(&g_mainLock);
    NoteMotion();
    // Scene fingerprint (from Harry Potter): BuildView calls, camera records and
    // camera objects per frame; logged each time it holds for 30 frames, so
    // menus, cutscenes, loading and gameplay can be told apart.
    {
        static unsigned candidate = ~0u, stable = 0, shown = ~0u;
        const unsigned c = g_callsLast.load(), r = g_camCallsLast.load(), o = g_camCountLast.load();
        static Settle cams;
        const bool camsHeld = cams.Frame(r, 29);
        if (camsHeld && live_config::Get()->GetBool("camera.settle_cameras_alone") && g_stableRecords.load() != r) {
            LOG_I("camera_hook: cameras per frame now %u (was %u)", r, g_stableRecords.load());
            g_stableRecords = r;
        }
        const unsigned key = ((c & 0x3FF) << 20) | ((r & 0x3FF) << 10) | (o & 0x3FF);
        if (key == candidate) {
            if (stable >= 29) g_stableCalls = c, g_stableRecords = r, g_stableObjects = o;
            if (++stable == 30 && key != shown) {
                shown = key;
                LOG_I("camera_hook: pattern now %u BuildView calls, %u camera records, %u camera objects per frame", c, r, o);
            }
        } else {
            candidate = key;
            stable = 0;
        }
    }

    // camdump: arm on the trigger file, record one frame, log it at the next Present.
    if (g_dumpActive.load()) {
        g_dumpActive = false;
        LogDump();
        // Main camera record, +0x80..+0x27C, to find the lens (recon).
        const float* rec = nullptr;
        AcquireSRWLockShared(&g_mainLock);
        rec = g_mainRecLast;
        ReleaseSRWLockShared(&g_mainLock);
        if (rec) LogRecord(rec);
    } else if (g_dumpArmed.load()) {
        g_dumpArmed = false;
        g_dumpCount = 0;
        g_dumpActive = true;
    } else {
        static unsigned tick = 0;
        if (++tick % 30 == 0) {
            const std::wstring trig = entry::ModDir() + L"\\lhobvr_camdump";
            if (GetFileAttributesW(trig.c_str()) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileW(trig.c_str());
                g_dumpArmed = true;
            }
        }
    }

    // diagnostics.recon: one line whenever the per-frame camera picture changes.
    if (cfg->GetBool("diagnostics.recon")) {
        static unsigned lastCalls = ~0u, lastCams = ~0u;
        const unsigned c = g_callsLast.load(), k = g_camCountLast.load();
        if (c != lastCalls || k != lastCams) {
            lastCalls = c;
            lastCams = k;
            float m[16];
            if (MainCameraWorld(m))
                LOG_I("recon: %u BuildView calls (%u camera records), %u objects, %u raised; main pos=(%.2f %.2f %.2f) "
                      "fwd=(%.2f %.2f %.2f)",
                      c, g_camCallsLast.load(), k, g_raisedLast.load(), m[12], m[13], m[14], m[8], m[9], m[10]);
            else
                LOG_I("recon: %u BuildView calls, %u cameras, no scene camera", c, k);
        }
    }
}

}  // namespace lhobvr::camera_hook
