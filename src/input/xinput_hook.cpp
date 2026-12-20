#include "input/xinput_hook.h"

#include <windows.h>
#include <xinput.h>

#include <MinHook.h>
#include <share.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <vector>

#include "core/config.h"
#include "core/entry.h"
#include "diagnostics/log.h"
#include "input/press_script.h"

namespace lhobvr::xinput_hook {
namespace {

using GetState_t = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
using GetCaps_t = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_CAPABILITIES*);
GetState_t g_realGetState = nullptr;
GetCaps_t g_realGetCaps = nullptr;
bool g_installed = false;
bool g_inject = false;  // dev.input_inject: test scripts + pad 0 always connected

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

DWORD WINAPI HookGetState(DWORD user, XINPUT_STATE* state) {
    ++g_polls;
    DWORD r = g_realGetState(user, state);
    if (user != 0 || !state) return r;
    if (!g_inject) return r;
    // Pad 0 always reads as connected while injection is on, so the game never
    // sees it appear/disappear (avoids "controller disconnected" prompts).
    if (r != ERROR_SUCCESS) {
        ZeroMemory(state, sizeof(*state));
        r = ERROR_SUCCESS;
    }
    const uint32_t inj = InjectedNow();
    if (inj != g_lastInjected) {
        g_lastInjected = inj;
        ++g_packet;
    }
    state->Gamepad.wButtons |= static_cast<WORD>(inj & 0xFFFF);
    if (inj & press::kStickUp) state->Gamepad.sThumbLY = 32767;
    if (inj & press::kStickDown) state->Gamepad.sThumbLY = -32768;
    if (inj & press::kStickLeft) state->Gamepad.sThumbLX = -32768;
    if (inj & press::kStickRight) state->Gamepad.sThumbLX = 32767;
    state->dwPacketNumber += g_packet;
    return r;
}

DWORD WINAPI HookGetCaps(DWORD user, DWORD flags, XINPUT_CAPABILITIES* caps) {
    DWORD r = g_realGetCaps(user, flags, caps);
    if (g_inject && user == 0 && caps && r != ERROR_SUCCESS) {
        ZeroMemory(caps, sizeof(*caps));
        caps->Type = XINPUT_DEVTYPE_GAMEPAD;
        caps->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
        caps->Gamepad.wButtons = 0xF3FF;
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
    if (!g_inject) return false;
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
    if (s != MH_OK) {
        LOG_E("xinput_hook: XInputGetState hook failed: %s", MH_StatusToString(s));
        return false;
    }
    if (gc && MH_CreateHook(gc, reinterpret_cast<void*>(&HookGetCaps), reinterpret_cast<void**>(&g_realGetCaps)) == MH_OK)
        MH_EnableHook(gc);
    g_installed = true;
    LOG_I("xinput_hook: injection ready (drop a script in lhobvr_press)");
    return true;
}

bool Installed() { return g_installed; }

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
