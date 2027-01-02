#include "input/xinput_hook.h"
#include "ui/vr_options.h"

#include <windows.h>
#include <xinput.h>

#include <MinHook.h>
#include <share.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "core/config.h"
#include "core/entry.h"
#include "diagnostics/frame_grab.h"
#include "diagnostics/log.h"
#include "core/game_settings.h"
#include "input/press_script.h"
#include "input/vr_gamepad.h"
#include "core/table_math.h"
#include "core/time_scale.h"
#include "render/camera_hook.h"
#include "render/tabletop.h"
#include "vr/xr_bridge.h"

namespace lhobvr::xinput_hook {
namespace {

using GetState_t = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
using GetCaps_t = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_CAPABILITIES*);
using SetState_t = DWORD(WINAPI*)(DWORD, XINPUT_VIBRATION*);
GetState_t g_realGetState = nullptr;
GetCaps_t g_realGetCaps = nullptr;
SetState_t g_realSetState = nullptr;
bool g_installed = false;
bool g_inject = false;  // dev.input_inject: test scripts + pad 0 always connected
bool g_vrPads = false;  // input.vr_controllers with VR on: the controllers feed pad 0
std::atomic<bool> g_vrSeen{false};
std::atomic<uint16_t> g_buttons{0};  // what the game last saw on pad 0
std::atomic<DWORD> g_lastPollTick{0};  // last time anyone (the game or PollIfIdle) read pad 0
void* g_getStateTarget = nullptr;       // XInputGetState (hooked: calling it runs HookGetState)
XINPUT_GAMEPAD g_lastPad{};

std::mutex g_mu;
std::vector<press::Step> g_script;
ULONGLONG g_scriptStart = 0;
uint32_t g_scriptTotal = 0;
uint32_t g_lastInjected = 0;
DWORD g_packet = 0x10000;

std::atomic<unsigned> g_polls{0}, g_pollsLastSecond{0};
DWORD g_lastSecondTick = 0;
DWORD g_lastTriggerPoll = 0;

uint32_t InjectedNow() {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_script.empty()) return 0;
    const ULONGLONG elapsed = GetTickCount64() - g_scriptStart;
    if (elapsed >= g_scriptTotal) {
        g_script.clear();
        LOG_I("xinput_hook: script done");
        return 0;
    }
    return press::ButtonsAt(g_script, static_cast<uint32_t>(elapsed));
}

bool LeftHanded() { return live_config::Get()->GetString("input.dominant_hand") == "left"; }

// From Harry Potter (input.stick_table_relative): in the table view the game
// moves the character relative to its own camera, which the viewer no longer
// sees; turn the left stick so "forward" = away from the viewer.
void RotateMoveStick(XINPUT_GAMEPAD& pad) {
    if (!live_config::Get()->GetBool("input.stick_table_relative")) return;
    float tableYaw, gameYaw;
    if (!tabletop::Headings(tableYaw, gameYaw)) return;
    float ox, oy;
    table::RotateStick(pad.sThumbLX, pad.sThumbLY, tableYaw, gameYaw, ox, oy);
    auto clamp = [](float v) -> SHORT { return static_cast<SHORT>(v > 32767.f ? 32767.f : (v < -32768.f ? -32768.f : v)); };
    pad.sThumbLX = clamp(ox);
    pad.sThumbLY = clamp(oy);
}

// From Harry Potter (table.adjust_in_vr): in the table view, hold the adjust
// grip and the sticks move the table instead of the character: right stick
// up/down = height, left/right = turn, left stick up/down = scale, right stick
// click = reset. Saved on release. Not while both triggers are held (hand swap).
void TableAdjust(FearVrInputState& s) {
    static std::mutex m;
    static bool active = false, changed = false, clickWas = false;
    static LONGLONG last = 0;
    static DWORD lastTick = 0;
    const auto cfg = live_config::Get();
    const int hand = cfg->GetString("table.adjust_button") == "right_grip" ? FEARVR_HAND_RIGHT : FEARVR_HAND_LEFT;
    const uint32_t handMask = hand == FEARVR_HAND_LEFT ? FEARVR_HAND_MASK_LEFT : FEARVR_HAND_MASK_RIGHT;
    const bool swapCombo = s.trigger[0] > 0.8f && s.trigger[1] > 0.8f;
    const bool held = cfg->GetBool("table.adjust_in_vr") && s.squeeze[hand] >= vr_gamepad::kGripOn && !swapCombo &&
                      !tabletop::GameViewActive();
    std::lock_guard<std::mutex> lock(m);
    const LONGLONG now = time_scale::RealQpc();
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    if (!held) {
        if (active && changed) tabletop::SaveAdjust();
        active = changed = false;
        return;
    }
    if (!active) {
        active = true;
        changed = false;
        last = now;
        clickWas = (s.buttons & FEARVR_IB_RIGHT_STICK) != 0;
        xr_bridge::Haptic(handMask, 0.25f, 0.03f);
        LOG_I("xinput_hook: table adjust on (grip %.2f / %.2f)", s.squeeze[0], s.squeeze[1]);
    }
    float dt = static_cast<float>(now - last) / static_cast<float>(f.QuadPart);
    last = now;
    if (dt < 0.0f || dt > 0.1f) dt = 0.0f;
    const auto dz = [](float v) { return std::fabs(v) < 0.2f ? 0.0f : (v - (v > 0 ? 0.2f : -0.2f)) / 0.8f; };
    const float rx = dz(s.turnX), ry = dz(s.turnY), ly = dz(s.moveY);
    bool hit = false;
    if (rx != 0.0f || ry != 0.0f || ly != 0.0f) {
        hit = tabletop::Adjust(ry * 0.25f * dt, -rx * 30.0f * dt, std::exp(ly * 0.47f * dt));
        changed = true;
    }
    const bool click = (s.buttons & FEARVR_IB_RIGHT_STICK) != 0;
    if (click && !clickWas) {
        tabletop::ResetAdjust();
        changed = true;
        xr_bridge::Haptic(FEARVR_HAND_MASK_LEFT | FEARVR_HAND_MASK_RIGHT, 0.5f, 0.15f);
    }
    clickWas = click;
    const DWORD t = time_scale::RealTicks();
    if (hit && t - lastTick > 300) {
        xr_bridge::Haptic(handMask, 0.4f, 0.04f);
        lastTick = t;
    }
    s.moveX = s.moveY = s.turnX = s.turnY = 0.0f;  // the game sees none of this
    s.squeeze[hand] = 0.0f;
    s.buttons &= ~(FEARVR_IB_LEFT_STICK | FEARVR_IB_RIGHT_STICK);
}

// From Harry Potter: hold both stick clicks (L3 + R3) for half a second ->
// recentre: your head now sits at the game camera.
void WatchRecenterCombo(const XINPUT_GAMEPAD& pad) {
    static DWORD heldSince = 0;
    static bool fired = false;
    const WORD both = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    if ((pad.wButtons & both) != both) {
        heldSince = 0;
        fired = false;
        return;
    }
    const DWORD now = GetTickCount();
    if (!heldSince) heldSince = now;
    if (!fired && now - heldSince >= 500) {
        fired = true;
        LOG_I("xinput_hook: L3 + R3 held - recentre");
        tabletop::RequestRecenter();
    }
}

// From Harry Potter: hold both grips + both triggers for 2 s to swap the main
// hand (input.swap_hands_combo), saved; both controllers buzz to confirm.
void WatchSwapCombo(const FearVrInputState& s) {
    static DWORD since = 0;
    static bool fired = false;
    const bool held = s.squeeze[0] > 0.8f && s.squeeze[1] > 0.8f && s.trigger[0] > 0.8f && s.trigger[1] > 0.8f;
    if (!held || !live_config::Get()->GetBool("input.swap_hands_combo")) {
        since = 0;
        fired = false;
        return;
    }
    const DWORD now = GetTickCount();
    if (!since) since = now;
    if (!fired && now - since >= 2000) {
        fired = true;
        live_config::Save({{"input.dominant_hand", LeftHanded() ? "right" : "left"}});
        LOG_I("xinput_hook: hands swapped - main hand is now %s", LeftHanded() ? "left" : "right");
        xr_bridge::Haptic(FEARVR_HAND_MASK_LEFT | FEARVR_HAND_MASK_RIGHT, 0.6f, 0.3f);
    }
}

// input.snapshot_button (from Harry Potter): left grip held + left stick click
// = a snapshot for a bug report: both eye pictures in lhobvr-logs and every
// camera of that moment in the log. The game does not see that click.
void WatchSnapshot(FearVrInputState& s) {
    static std::atomic<bool> was{false};
    if (!live_config::Get()->GetBool("input.snapshot_button")) return;
    const bool now = vr_gamepad::SnapshotHeld(s);
    if (now) s.buttons &= ~FEARVR_IB_LEFT_STICK;
    if (now && !was.exchange(now)) {
        LOG_I("SNAPSHOT %02d taken by the player (cameras in the camdump lines)", frame_grab::Snapshot());
        camera_hook::DumpNextFrame();
        xr_bridge::Haptic(FEARVR_HAND_MASK_LEFT | FEARVR_HAND_MASK_RIGHT, 0.8f, 0.08f);
    }
    if (!now) was = false;
}

// From Harry Potter (diagnostics.input_log): one log line per change of what
// the game sees on pad 0, so a headset session can be replayed.
const char* Dir8(SHORT x, SHORT y) {
    const float fx = x / 32767.0f, fy = y / 32767.0f;
    if (fx * fx + fy * fy < 0.25f * 0.25f) return "-";
    static const char* const k[8] = {"E", "NE", "N", "NW", "W", "SW", "S", "SE"};
    const float a = std::atan2(fy, fx);
    int i = static_cast<int>(std::floor((a + 3.14159265f / 8) / (3.14159265f / 4)));
    return k[(i % 8 + 8) % 8];
}
void LogInput(const XINPUT_GAMEPAD& pad) {
    if (!live_config::Get()->GetBool("diagnostics.input_log")) return;
    static WORD lastB = 0xFFFF;
    static const char* lastL = "";
    static const char* lastR = "";
    static bool lastLT = false, lastRT = false;
    const char* l = Dir8(pad.sThumbLX, pad.sThumbLY);
    const char* rr = Dir8(pad.sThumbRX, pad.sThumbRY);
    const bool lt = pad.bLeftTrigger > 64, rt = pad.bRightTrigger > 64;
    if (pad.wButtons == lastB && l == lastL && rr == lastR && lt == lastLT && rt == lastRT) return;
    lastB = pad.wButtons, lastL = l, lastR = rr, lastLT = lt, lastRT = rt;
    LOG_I("input: buttons 0x%04X left %s right %s LT %d RT %d (3D %s)", pad.wButtons, l, rr, lt, rt,
          tabletop::Active() ? "on" : "off");
}

// Pad 0 as the game sees it = real gamepad + VR controllers (input.vr_controllers)
// + developer test scripts (dev.input_inject), merged. SteamVR gives the Steam
// Frame controllers to the headset program, which reads them through OpenXR and
// shares them with the mod every headset frame (Harry Potter's D-012).
DWORD WINAPI HookGetState(DWORD user, XINPUT_STATE* state) {
    ++g_polls;
    if (user == 0) g_lastPollTick = GetTickCount();
    DWORD r = g_realGetState(user, state);
    if (user != 0 || !state) return r;
    const bool realOk = r == ERROR_SUCCESS;
    XINPUT_GAMEPAD pad{};
    if (realOk) pad = state->Gamepad;
    const auto cfg = live_config::Get();
    FearVrInputState vr{};
    const bool vrOk = g_vrPads && cfg->GetBool("input.vr_controllers") && xr_bridge::ReadInput(vr);
    if (vrOk) {
        WatchSwapCombo(vr);
        WatchSnapshot(vr);
        TableAdjust(vr);
        // outside 3D scenes (menus, logos, loading) either hand confirms
        const bool menu = cfg->GetBool("input.menu_either_hand") && !tabletop::Active() && !tabletop::CinemaPlay();
        const XINPUT_GAMEPAD mapped = vr_gamepad::Map(vr, LeftHanded(), menu, cfg->GetBool("input.left_stick_walks"));
        pad = vr_gamepad::Merge(pad, mapped);
        if (!g_vrSeen.exchange(true))
            LOG_I("xinput_hook: VR controllers active (pad 0 = controllers%s; %s layout)", realOk ? " + gamepad" : "",
                  (vr.flags & FEARVR_IF_FRAME_PROFILE) ? "Steam Frame" : "generic");
    }
    static int lastVrState = -1;
    if (g_vrPads && g_vrSeen.load() && lastVrState != (vrOk ? 1 : 0)) {
        if (vrOk) {
            if (lastVrState == 0) LOG_I("xinput_hook: VR controllers reaching the game again");
        } else {
            LOG_I("xinput_hook: VR controllers not reaching the game (%s)", xr_bridge::InputStatus());
        }
        lastVrState = vrOk ? 1 : 0;
    }
    static DWORD lastWhy = 0;
    if (g_vrPads && !g_vrSeen.load() && GetTickCount() - lastWhy > 10000) {
        lastWhy = GetTickCount();
        LOG_I("xinput_hook: no VR controller input yet (%s)", xr_bridge::InputStatus());
    }
    // once controllers were seen (or injection is on) pad 0 stays connected, so
    // the headset losing focus never pops a "controller disconnected" prompt
    const bool synthetic = g_vrSeen.load() || g_inject;
    if (g_inject) {
        const uint32_t inj = InjectedNow();
        pad.wButtons |= static_cast<WORD>(inj & 0xFFFF);
        if (inj & press::kStickUp) pad.sThumbLY = 32767;
        if (inj & press::kStickDown) pad.sThumbLY = -32768;
        if (inj & press::kStickLeft) pad.sThumbLX = -32768;
        if (inj & press::kStickRight) pad.sThumbLX = 32767;
    }
    if (!realOk && !synthetic) return r;
    vr_options::FilterPad(pad);  // hold View: VR Options; while open the rows take the pad
    WatchRecenterCombo(pad);
    RotateMoveStick(pad);  // after merging, so every source walks "away from you"
    g_buttons = pad.wButtons;
    LogInput(pad);
    if (synthetic) {
        if (memcmp(&pad, &g_lastPad, sizeof(pad)) != 0) {
            g_lastPad = pad;
            ++g_packet;
        }
        state->dwPacketNumber = g_packet;
        r = ERROR_SUCCESS;
    }
    state->Gamepad = pad;
    return r;
}

// Game rumble -> controller rumble (input.vr_rumble): heavy motor -> off hand,
// light motor -> main hand, refreshed every 50 ms while it lasts.
DWORD WINAPI HookSetState(DWORD user, XINPUT_VIBRATION* vib) {
    DWORD r = g_realSetState(user, vib);
    if (user != 0 || !vib) return r;
    if (r != ERROR_SUCCESS && (g_vrSeen.load() || g_inject)) r = ERROR_SUCCESS;
    if (!g_vrSeen.load() || !live_config::Get()->GetBool("input.vr_rumble")) return r;
    static DWORD lastSent = 0;
    static bool rumbling = false;
    const DWORD now = GetTickCount();
    float amp = 0.0f;
    const uint32_t hands = vr_gamepad::RumbleHands(vib->wLeftMotorSpeed, vib->wRightMotorSpeed, LeftHanded(), amp);
    if (hands) {
        if (!rumbling || now - lastSent >= 50) {
            xr_bridge::Haptic(hands, amp, 0.1f);
            lastSent = now;
        }
        rumbling = true;
    } else if (rumbling) {
        xr_bridge::Haptic(FEARVR_HAND_MASK_LEFT | FEARVR_HAND_MASK_RIGHT, 0.0f, 0.001f);
        rumbling = false;
    }
    return r;
}

DWORD WINAPI HookGetCaps(DWORD user, DWORD flags, XINPUT_CAPABILITIES* caps) {
    DWORD r = g_realGetCaps(user, flags, caps);
    if ((g_inject || g_vrSeen.load()) && user == 0 && caps && r != ERROR_SUCCESS) {
        ZeroMemory(caps, sizeof(*caps));
        caps->Type = XINPUT_DEVTYPE_GAMEPAD;
        caps->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
        caps->Gamepad.wButtons = 0xF3FF;
        caps->Gamepad.bLeftTrigger = caps->Gamepad.bRightTrigger = 0xFF;
        caps->Vibration.wLeftMotorSpeed = caps->Vibration.wRightMotorSpeed = 0xFFFF;
        r = ERROR_SUCCESS;
    }
    return r;
}

std::wstring TriggerPath() { return entry::ModDir() + L"\\lhobvr_press"; }

}  // namespace

bool Install() {
    if (g_installed) return true;
    const auto cfg = live_config::Get();
    g_inject = cfg->GetBool("dev.input_inject");
    g_vrPads = cfg->GetBool("features.vr_enabled") && game_settings::InGame();
    if (!g_inject && !g_vrPads) return false;
    HMODULE xi = GetModuleHandleW(L"xinput1_3.dll");
    if (!xi) xi = LoadLibraryW(L"xinput1_3.dll");
    if (!xi) {
        LOG_E("xinput_hook: xinput1_3.dll not loaded - injection off");
        return false;
    }
    void* gs = reinterpret_cast<void*>(GetProcAddress(xi, "XInputGetState"));
    void* gc = reinterpret_cast<void*>(GetProcAddress(xi, "XInputGetCapabilities"));
    MH_STATUS s = gs ? MH_CreateHook(gs, reinterpret_cast<void*>(&HookGetState), reinterpret_cast<void**>(&g_realGetState))
                     : MH_ERROR_FUNCTION_NOT_FOUND;
    if (s == MH_OK) s = MH_EnableHook(gs);
    if (s == MH_OK) g_getStateTarget = gs;
    if (s != MH_OK) {
        LOG_E("xinput_hook: XInputGetState hook failed: %s", MH_StatusToString(s));
        return false;
    }
    if (gc && MH_CreateHook(gc, reinterpret_cast<void*>(&HookGetCaps), reinterpret_cast<void**>(&g_realGetCaps)) == MH_OK)
        MH_EnableHook(gc);
    void* ss = reinterpret_cast<void*>(GetProcAddress(xi, "XInputSetState"));
    if (ss && MH_CreateHook(ss, reinterpret_cast<void*>(&HookSetState), reinterpret_cast<void**>(&g_realSetState)) == MH_OK)
        MH_EnableHook(ss);
    g_installed = true;
    if (g_inject) LOG_I("xinput_hook: injection ready (drop a script in lhobvr_press)");
    if (g_vrPads) LOG_I("xinput_hook: VR controllers feed pad 0 when input.vr_controllers is on (now %s)",
                        cfg->GetBool("input.vr_controllers") ? "on" : "off");
    return true;
}

bool Installed() { return g_installed; }
uint16_t Buttons() { return g_buttons.load(); }

// From Harry Potter: during story cutscenes the game stops reading the
// controller, so fast-forward reads it itself (through the hook, so the VR
// controllers count too).
bool PollIfIdle() {
    if (!g_installed || !g_getStateTarget) return false;
    if (GetTickCount() - g_lastPollTick.load() < 100) return false;
    XINPUT_STATE s{};
    reinterpret_cast<DWORD(WINAPI*)(DWORD, XINPUT_STATE*)>(g_getStateTarget)(0, &s);
    return true;
}

bool Run(const std::string& script, std::string& error) {
    std::vector<press::Step> steps;
    if (!press::Parse(script, steps, error)) return false;
    std::lock_guard<std::mutex> lock(g_mu);
    g_script = std::move(steps);
    g_scriptTotal = press::TotalMs(g_script);
    g_scriptStart = GetTickCount64();
    return true;
}

bool Busy() {
    std::lock_guard<std::mutex> lock(g_mu);
    return !g_script.empty() && GetTickCount64() - g_scriptStart < g_scriptTotal;
}

unsigned PollsLastSecond() { return g_pollsLastSecond; }

void OnPresent() {
    if (!g_installed || !g_inject) return;
    const DWORD now = GetTickCount();
    if (now - g_lastSecondTick >= 1000) {
        g_pollsLastSecond = g_polls.exchange(0);
        g_lastSecondTick = now;
    }
    if (now - g_lastTriggerPoll < 200) return;
    g_lastTriggerPoll = now;
    const std::wstring path = TriggerPath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    std::string text;
    if (FILE* f = _wfsopen(path.c_str(), L"rb", _SH_DENYNO)) {
        char buf[4096];
        const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        text.assign(buf, n);
    } else {
        return;  // still being written; try again next poll
    }
    DeleteFileW(path.c_str());
    for (char& c : text)
        if (c == '\r' || c == '\n') c = ' ';
    std::string err;
    if (Run(text, err))
        LOG_I("xinput_hook: playing '%s' (game polls pad %u/s)", text.c_str(), g_pollsLastSecond.load());
    else
        LOG_W("xinput_hook: press script rejected: %s", err.c_str());
}

}  // namespace lhobvr::xinput_hook
