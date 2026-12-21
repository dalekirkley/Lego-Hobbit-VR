// VR Options, ported from Harry Potter (src/ui/vr_options.cpp there, D-038).
// Same rows, same steps, same saving. What differs (D-017): Harry Potter put a
// "VR Options" line in the game's pause menu and let the game draw our rows;
// The Hobbit's menus are scene data, so here the rows open by holding View
// (Back) for 1 s, are drawn by the mod (osd::DrawMenu), and read the pad
// themselves. A short View press still reaches the game.
#include "ui/vr_options.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

#include "core/config.h"
#include "core/time_scale.h"
#include "diagnostics/log.h"
#include "render/osd.h"
#include "render/tabletop.h"

namespace lhobvr::vr_options {
namespace {

enum Row {
    kRowSs, kRowWindow, kRowFree, kRowMovie, kRowDepth, kRowHud, kRowHudDist, kRowHudSize,
    kRowHand, kRowArea, kRowReset, kRowClose, kRowCount
};
// one list: we draw it ourselves, so Harry Potter's 7-line pages are not needed
constexpr uint32_t kHoldMs = 1000;

std::atomic<bool> g_open{false};
std::atomic<int> g_cursor{0};
bool g_dirty = false;  // view box / supersampling changed since the last save
enum class Reset { kIdle, kAsk, kDone };
Reset g_reset = Reset::kIdle;
char g_text[kRowCount][48];

bool Enabled() { return live_config::Get()->GetBool("ui.vr_options"); }
bool IsSwitch(int row) {  // two choices: one push changes it, no repeat while held
    return row == kRowFree || row == kRowMovie || row == kRowHud || row == kRowHand || row == kRowArea;
}
bool FreeCamera() { return live_config::Get()->GetString("play.view") == "table"; }
bool Movie3D() { return live_config::Get()->GetBool("cutscene.screen_3d"); }
// hud.panel off (lhobvr.ini only) paints the HUD on the eyes: still "on"
bool HudOn() {
    const auto cfg = live_config::Get();
    return cfg->GetBool("hud.panel_show") || !cfg->GetBool("hud.panel");
}
bool LeftHand() { return live_config::Get()->GetString("input.dominant_hand") == "left"; }

void SaveIfDirty() {
    if (!g_dirty) return;
    g_dirty = false;
    tabletop::SaveFade();  // view box, edge and supersampling, to lhobvr.ini
}

void OpenRows() {
    g_cursor = 0;
    g_reset = Reset::kIdle;
    g_open = true;
    LOG_I("vr_options: opened (View held %u ms)", kHoldMs);
}

void Close(const char* why) {
    if (!g_open.exchange(false)) return;
    g_reset = Reset::kIdle;
    SaveIfDirty();
    LOG_I("vr_options: closed (%s)", why);
}

// One step of a number setting, kept on the step grid and inside lo..hi.
void Step(const char* key, float step, int dir, float lo, float hi) {
    const float now = static_cast<float>(live_config::Get()->GetFloat(key));
    float next = std::round(now / step + static_cast<float>(dir)) * step;
    next = next < lo ? lo : next > hi ? hi : next;
    if (std::fabs(next - now) < 0.001f) return;
    char v[16];
    snprintf(v, sizeof(v), "%.2f", next);
    live_config::Save({{key, v}});
    LOG_I("vr_options: %s %s", key, v);
}

void ResetAll() {
    float w = 2.5f, soft = 1.0f, u = 0.0f, v = 0.0f, ss = 1.0f;
    tabletop::FadeReadout(w, soft, u, v, ss);
    tabletop::ResetFade();
    tabletop::AdjustSupersampling(1.0f - ss);
    tabletop::SaveFade();
    g_dirty = false;
    const bool ok = live_config::ResetToDefaults({"play.view", "cutscene.screen_3d", "cutscene.screen_3d_strength",
                                                  "hud.panel", "hud.panel_show", "hud.panel_distance", "hud.panel_width",
                                                  "input.dominant_hand", "play.return_to_area"});
    LOG_I("vr_options: all rows reset to defaults%s", ok ? "" : " - FAILED to write lhobvr.ini");
}

void Change(int row, int dir) {
    if (row == kRowSs) {
        tabletop::AdjustSupersampling(0.1f * static_cast<float>(dir));
        g_dirty = true;
    } else if (row == kRowWindow) {
        float w = 2.5f, soft = 1.0f, u = 0.0f, v = 0.0f, ss = 1.0f;
        tabletop::FadeReadout(w, soft, u, v, ss);
        const float target = std::round((w + 0.25f * static_cast<float>(dir)) * 4.0f) / 4.0f;
        if (w > 0.0f) tabletop::AdjustFade(target / w, 0.0f);
        g_dirty = true;
    } else if (row == kRowFree) {
        const bool on = !FreeCamera();
        live_config::Save({{"play.view", on ? "table" : "game_camera"}});
        LOG_I("vr_options: free camera %s", on ? "on (table view)" : "off (game camera)");
    } else if (row == kRowMovie) {
        const bool on = !Movie3D();
        live_config::Save({{"cutscene.screen_3d", on ? "true" : "false"}});
        LOG_I("vr_options: cutscenes %s", on ? "as a 3D movie" : "flat");
    } else if (row == kRowDepth) {
        Step("cutscene.screen_3d_strength", 0.1f, dir, 0.1f, 1.5f);
    } else if (row == kRowHud) {
        const bool on = !HudOn();
        live_config::Save({{"hud.panel", "true"}, {"hud.panel_show", on ? "true" : "false"}});
        LOG_I("vr_options: HUD %s", on ? "on" : "off");
    } else if (row == kRowHudDist) {
        Step("hud.panel_distance", 0.1f, dir, 0.6f, 4.0f);
    } else if (row == kRowHudSize) {
        Step("hud.panel_width", 0.1f, dir, 0.4f, 4.0f);
    } else if (row == kRowHand) {
        const bool left = !LeftHand();
        live_config::Save({{"input.dominant_hand", left ? "left" : "right"}});
        LOG_I("vr_options: main hand %s", left ? "left" : "right");
    } else if (row == kRowArea) {
        const bool on = !live_config::Get()->GetBool("play.return_to_area");
        live_config::Save({{"play.return_to_area", on ? "true" : "false"}});
        LOG_I("vr_options: return to play area %s", on ? "on" : "off");
    }
}

// A on a row: switches change, Reset asks once more, Close closes.
void Choose(int row) {
    if (IsSwitch(row)) Change(row, 1);
    else if (row == kRowReset) {
        if (g_reset == Reset::kAsk) ResetAll(), g_reset = Reset::kDone;
        else g_reset = Reset::kAsk;
    } else if (row == kRowClose) Close("Close");
}

void BuildRows() {
    float w = 2.5f, soft = 1.0f, u = 0.0f, v = 0.0f, ss = 1.0f;
    tabletop::FadeReadout(w, soft, u, v, ss);
    const auto cfg = live_config::Get();
    snprintf(g_text[kRowSs], sizeof(g_text[0]), "Supersampling  %.1f", ss);
    snprintf(g_text[kRowWindow], sizeof(g_text[0]), "View Box  %.2f", w);
    snprintf(g_text[kRowFree], sizeof(g_text[0]), "Free Camera  %s", FreeCamera() ? "On" : "Off");
    snprintf(g_text[kRowMovie], sizeof(g_text[0]), "Cutscenes  %s", Movie3D() ? "3D Movie" : "Flat");
    snprintf(g_text[kRowDepth], sizeof(g_text[0]), "3D Strength  %.1f", cfg->GetFloat("cutscene.screen_3d_strength"));
    snprintf(g_text[kRowHud], sizeof(g_text[0]), "HUD  %s", HudOn() ? "On" : "Off");
    snprintf(g_text[kRowHudDist], sizeof(g_text[0]), "HUD Distance  %.1f", cfg->GetFloat("hud.panel_distance"));
    snprintf(g_text[kRowHudSize], sizeof(g_text[0]), "HUD Size  %.1f", cfg->GetFloat("hud.panel_width"));
    snprintf(g_text[kRowHand], sizeof(g_text[0]), "Main Hand  %s", LeftHand() ? "Left" : "Right");
    snprintf(g_text[kRowArea], sizeof(g_text[0]), "Return To Play Area  %s", cfg->GetBool("play.return_to_area") ? "On" : "Off");
    snprintf(g_text[kRowReset], sizeof(g_text[0]), "%s", g_reset == Reset::kAsk ? "Press A Again To Reset" :
             g_reset == Reset::kDone ? "Reset Done" : "Reset To Defaults");
    snprintf(g_text[kRowClose], sizeof(g_text[0]), "Close (B)");
}

}  // namespace

bool Open() { return g_open.load(); }

void FilterPad(XINPUT_GAMEPAD& pad) {
    static WORD lastButtons = 0;
    static uint32_t viewSince = 0;      // View went down (0 = up)
    static bool viewUsed = false;       // this View hold opened/closed the rows
    static uint32_t replayUntil = 0;    // short View press handed to the game afterwards
    static int heldDir = 0, heldV = 0;
    static uint32_t heldSince = 0, lastRepeat = 0, vSince = 0, vRepeat = 0;
    static WORD swallow = 0;            // buttons that acted on our rows: hidden from the game until let go
    const uint32_t now = time_scale::RealTicks();
    swallow &= pad.wButtons;
    if (!Enabled()) {
        if (g_open) Close("ui.vr_options off");
        lastButtons = pad.wButtons;
        viewSince = 0;
        return;
    }
    // --- the door: hold View for kHoldMs ----------------------------------------
    const bool view = (pad.wButtons & XINPUT_GAMEPAD_BACK) != 0;
    if (view) {
        if (!viewSince) viewSince = now ? now : 1, viewUsed = false;
        if (!viewUsed && now - viewSince >= kHoldMs) {
            viewUsed = true;
            if (g_open) Close("View held");
            else OpenRows();
        }
    } else if (viewSince) {
        if (!viewUsed && !g_open) replayUntil = now + 120;  // a short press is the game's
        viewSince = 0;
    }
    // View is ours while held (we cannot know yet whether it becomes a hold)
    pad.wButtons &= static_cast<WORD>(~XINPUT_GAMEPAD_BACK);
    if (now < replayUntil) pad.wButtons |= XINPUT_GAMEPAD_BACK;

    if (!g_open) {
        lastButtons = pad.wButtons;
        heldDir = heldV = 0;
        pad.wButtons &= static_cast<WORD>(~swallow);
        return;
    }
    // --- the rows: up/down choose, left/right change, A acts, B closes -----------
    const WORD down = static_cast<WORD>(pad.wButtons & ~lastButtons);
    lastButtons = pad.wButtons;
    int v = 0, dir = 0;
    if ((pad.wButtons & XINPUT_GAMEPAD_DPAD_UP) || pad.sThumbLY > 16000) v = -1;
    if ((pad.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) || pad.sThumbLY < -16000) v = 1;
    if ((pad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) || pad.sThumbLX < -16000) dir = -1;
    if ((pad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) || pad.sThumbLX > 16000) dir = 1;
    int row = g_cursor.load();
    auto move = [&](int d) {
        row = (row + d + kRowCount) % kRowCount;
        g_cursor = row;
        if (row != kRowReset && g_reset != Reset::kIdle) g_reset = Reset::kIdle;
    };
    if (v != heldV) {
        heldV = v;
        vSince = vRepeat = now;
        if (v) move(v);
    } else if (v && now - vSince > 400 && now - vRepeat > 150) {
        vRepeat = now;
        move(v);
    }
    if (dir != heldDir) {
        heldDir = dir;
        heldSince = lastRepeat = now;
        if (dir) Change(row, dir);
    } else if (dir && !IsSwitch(row) && now - heldSince > 400 && now - lastRepeat > 120) {
        lastRepeat = now;
        Change(row, dir);
    }
    if (down & XINPUT_GAMEPAD_A) Choose(row);
    if (down & XINPUT_GAMEPAD_B) Close("B");
    swallow |= static_cast<WORD>(pad.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B));
    // the game gets nothing while the rows show (the character stands still)
    pad = XINPUT_GAMEPAD{};
}

void OnPresent(IDirect3DDevice9* dev) {
    if (!g_open.load()) return;
    BuildRows();
    const char* lines[kRowCount];
    for (int i = 0; i < kRowCount; ++i) lines[i] = g_text[i];
    osd::DrawMenu(dev, lines, kRowCount, g_cursor.load());
}

}  // namespace lhobvr::vr_options
