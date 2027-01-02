// VR Options, ported from Harry Potter (src/ui/vr_options.cpp there, D-038).
// Same rows, same steps, same saving. Two doors (D-017, D-018):
//  - a "VR Options" line in the game's own pause menu, right after Options.
//    The Hobbit's in-game pause menu is the same immediate-mode menu as Harry
//    Potter's (only the title screen uses the newer scene UI): a draw function
//    prints every line each frame through one line printer, and a control
//    function acts on the chosen line by counting lines the same way. The
//    rows then show IN the pause menu, drawn by the game, two pages of 7.
//  - holding View (Back) for 1 s anywhere: the mod draws the rows itself
//    (osd::DrawMenu), one list. A short View press still reaches the game.
#include "ui/vr_options.h"

#include <MinHook.h>
#include <intrin.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "core/config.h"
#include "core/entry.h"
#include "core/time_scale.h"
#include "diagnostics/log.h"
#include "render/osd.h"
#include "render/tabletop.h"

namespace lhobvr::vr_options {
namespace {

// --- game code (build 475949), offsets from the exe base (D-018) --------------
// PrintLine(menu, text, alpha), cdecl: prints one menu line (Harry Potter's
// 0x62C5B0; the same opening instructions in a slightly different order).
constexpr uintptr_t kPrintLineRva = 0x3E4530;
constexpr unsigned char kPrintLineSig[16] = {0x8A, 0x44, 0x24, 0x0C, 0x83, 0xEC, 0x14, 0xC6,
                                             0x44, 0x24, 0x20, 0x80, 0x3C, 0x80, 0x77, 0x04};
// PauseDraw(menu) and PauseControl(menu), cdecl: row id 2 of the menu table at
// exe+0x132F654 (28-byte rows: id, init, draw, control). 0x100 = "any byte"
// (absolute addresses, which move with the exe).
constexpr uintptr_t kPauseDrawRva = 0x9A9040;
constexpr uint16_t kPauseDrawSig[16] = {0x51, 0x8B, 0x0D, 0x100, 0x100, 0x100, 0x100, 0x8B,
                                        0x01, 0x8B, 0x90, 0x78, 0x04, 0x00, 0x00, 0x6A};
constexpr uintptr_t kPauseControlRva = 0x9A8D00;
constexpr uint16_t kPauseControlSig[16] = {0x80, 0x3D, 0x100, 0x100, 0x100, 0x100, 0x00, 0x74,
                                           0x05, 0xE8, 0xB2, 0x9C, 0x07, 0x00, 0x8B, 0x0D};
// Return address of the draw's PrintLine call for "Options" (text 0x22): our
// line goes right after it. The 5 bytes before it are that call.
constexpr uintptr_t kAfterOptionsRva = 0x9A9174;
constexpr unsigned char kAfterOptionsSig[5] = {0xE8, 0xBC, 0xB3, 0xA3, 0xFF};

// Menu object fields (pause menu at exe+0x1798810; seen at runtime 2026-12-21:
// cursor moved 0..5 there while the pause menu cursor moved)
constexpr int kCursor = 0x0A;  // int16: highlighted line
constexpr int kFirst = 0x0E;   // int16
constexpr int kLast = 0x12;    // int16: last line the cursor may reach
constexpr int kSel = 0x40;     // int32: chosen line (Harry Potter +0x34)
constexpr int kSel2 = 0x48;    // int32: another copy (Harry Potter +0x3C)
constexpr int kChosen = 0x70;  // int32: A pressed on a line this frame (Harry Potter +0x64)
constexpr int kBackPressed = 0x78;  // int32: B pressed this frame
constexpr int kLines = 0x9C;   // int32: lines printed so far (Harry Potter +0x8C)

int16_t& I16(uint8_t* m, int o) { return *reinterpret_cast<int16_t*>(m + o); }
int32_t& I32(uint8_t* m, int o) { return *reinterpret_cast<int32_t*>(m + o); }

using MenuFn = void(__cdecl*)(uint8_t*);
using PrintLineFn = void(__cdecl*)(uint8_t*, const char*, int);
PrintLineFn g_realPrint = nullptr;
MenuFn g_realDraw = nullptr;
MenuFn g_realControl = nullptr;
uintptr_t g_afterOptions = 0;
bool g_hooked = false;

enum Row {
    kRowSs, kRowWindow, kRowFree, kRowMovie, kRowDepth, kRowHud, kRowHudDist, kRowHudSize,
    kRowHand, kRowArea, kRowSmooth, kRowReset, kRowMore, kRowBack, kRowClose, kRowCinema, kRowCinema3D, kRowScreens, kRowCount
};
// In the pause menu: two pages, as in Harry Potter (more lines run into the
// game's own pause screen info).
constexpr int kMaxPageLines = 8;
constexpr Row kPages[3][kMaxPageLines] = {
    {kRowCinema, kRowSs, kRowWindow, kRowFree, kRowScreens, kRowMore, kRowBack},
    {kRowHud, kRowHudDist, kRowHudSize, kRowHand, kRowArea, kRowReset, kRowBack},
    {kRowCinema3D, kRowMovie, kRowDepth, kRowSmooth, kRowBack},
};
constexpr int kPageCount[3] = {7, 7, 5};
#define kPageLines (kPageCount[g_page])
constexpr int kPageLine[3] = {0, 5, 4};  // the line on the first page that opens each page
static_assert(kPages[0][kPageLine[1]] == kRowMore && kPages[0][kPageLine[2]] == kRowScreens);
// Drawn by the mod (View held): one list.
constexpr Row kList[] = {kRowCinema, kRowCinema3D, kRowSs, kRowWindow, kRowFree, kRowMovie, kRowDepth, kRowSmooth, kRowHud, kRowHudDist,
                         kRowHudSize, kRowHand, kRowArea, kRowReset, kRowClose};
constexpr int kListLines = sizeof(kList) / sizeof(kList[0]);
constexpr uint32_t kHoldMs = 1000;
constexpr const char* kEntry = "VR Options";

enum class Door { kNone, kPause, kOverlay };
std::atomic<Door> g_door{Door::kNone};
std::atomic<int> g_cursor{0};   // overlay: line in kList
int g_page = 0;                 // pause menu: page
uint8_t* g_menu = nullptr;      // the pause menu object, from its draw
bool g_inDraw = false;
int g_printed = 0;              // lines printed in this draw
int g_ourLine = -1;             // our entry's line in the pause menu
std::atomic<uint32_t> g_lastDraw{0};  // real ms of the last pause-menu draw
bool g_dirty = false;           // view box / supersampling changed since the last save
enum class Reset { kIdle, kAsk, kDone };
Reset g_reset = Reset::kIdle;
char g_text[kRowCount][48];

bool Enabled() { return live_config::Get()->GetBool("ui.vr_options"); }
bool PauseShowing() { return g_hooked && time_scale::RealTicks() - g_lastDraw.load() < 500; }
int PageRow(int line) { return line >= 0 && line < kPageLines ? kPages[g_page][line] : -1; }
int PauseRow() { return g_menu ? PageRow(I16(g_menu, kCursor) - I16(g_menu, kFirst)) : -1; }
int CurrentRow() {
    if (g_door == Door::kPause) return PauseRow();
    const int c = g_cursor.load();
    return c >= 0 && c < kListLines ? kList[c] : -1;
}
bool IsSwitch(int row) {  // two choices: one push changes it, no repeat while held
    return row == kRowCinema || row == kRowCinema3D || row == kRowFree || row == kRowMovie || row == kRowHud || row == kRowHand || row == kRowArea || row == kRowSmooth;
}
bool Cinema() { return live_config::Get()->GetBool("play.cinema"); }
bool Cinema3D() { return live_config::Get()->GetBool("play.cinema_3d"); }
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

void SetPauseCursor(int line) {
    if (!g_menu) return;
    const int abs = I16(g_menu, kFirst) + line;
    I16(g_menu, kCursor) = static_cast<int16_t>(abs);
    I32(g_menu, kSel) = I32(g_menu, kSel2) = line;
}

void OpenAt(Door door, const char* why) {
    g_reset = Reset::kIdle;
    g_page = 0;
    g_cursor = 0;
    g_door = door;
    if (door == Door::kPause) SetPauseCursor(0);
    LOG_I("vr_options: opened (%s)", why);
}

void Close(const char* why) {
    const Door was = g_door.exchange(Door::kNone);
    if (was == Door::kNone) return;
    g_reset = Reset::kIdle;
    g_page = 0;
    SaveIfDirty();
    if (was == Door::kPause && g_ourLine >= 0) SetPauseCursor(g_ourLine);  // back on our line
    LOG_I("vr_options: closed (%s)", why);
}

void GoTo(int page, int line) {
    g_page = page;
    g_reset = Reset::kIdle;
    SetPauseCursor(line);
    LOG_I("vr_options: page %d", page + 1);
}

// Back or B: second page -> first page -> pause menu.
void GoBack(const char* why) {
    if (g_door == Door::kPause && g_page) GoTo(0, kPageLine[g_page]);
    else Close(why);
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
    const bool ok = live_config::ResetToDefaults({"play.cinema", "play.cinema_3d", "play.view", "cutscene.screen_3d", "cutscene.screen_3d_strength",
                                                  "hud.panel", "hud.panel_show", "hud.panel_distance", "hud.panel_width",
                                                  "input.dominant_hand", "play.return_to_area", "vr.pair_same_moment", "cutscene.smooth_audio_clock", "table.gameplay_screen"});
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
    } else if (row == kRowCinema) {
        const bool on = !Cinema();
        live_config::Save({{"play.cinema", on ? "true" : "false"}});
        LOG_I("vr_options: cinema mode %s", on ? "on" : "off");
    } else if (row == kRowCinema3D) {
        const bool on = !Cinema3D();
        live_config::Save({{"play.cinema_3d", on ? "true" : "false"}});
        LOG_I("vr_options: cinema mode %s", on ? "in 3D" : "flat");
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
    } else if (row == kRowSmooth) {  // cutscene.smooth_audio_clock (BUG-015)
        const bool on = !live_config::Get()->GetBool("cutscene.smooth_audio_clock");
        live_config::Save({{"cutscene.smooth_audio_clock", on ? "true" : "false"}});
        LOG_I("vr_options: smooth cutscenes %s", on ? "on" : "off");
    }
}

// A on a row: switches change, Reset asks once more, More/Back/Close move.
void Choose(int row) {
    if (IsSwitch(row)) Change(row, 1);
    else if (row == kRowReset) {
        if (g_reset == Reset::kAsk) ResetAll(), g_reset = Reset::kDone;
        else g_reset = Reset::kAsk;
    } else if (row == kRowMore) GoTo(1, 0);
    else if (row == kRowScreens) GoTo(2, 0);
    else if (row == kRowBack) GoBack("Back");
    else if (row == kRowClose) Close("Close");
}

void BuildRows() {
    float w = 2.5f, soft = 1.0f, u = 0.0f, v = 0.0f, ss = 1.0f;
    tabletop::FadeReadout(w, soft, u, v, ss);
    const auto cfg = live_config::Get();
    snprintf(g_text[kRowSs], sizeof(g_text[0]), "Supersampling  %.1f", ss);
    snprintf(g_text[kRowWindow], sizeof(g_text[0]), "View Box  %.2f", w);
    snprintf(g_text[kRowCinema], sizeof(g_text[0]), "Cinema Mode  %s", Cinema() ? "On" : "Off");
    snprintf(g_text[kRowCinema3D], sizeof(g_text[0]), "Cinema Mode 3D  %s", Cinema3D() ? "On" : "Off");
    snprintf(g_text[kRowScreens], sizeof(g_text[0]), "3D And Cutscenes");
    snprintf(g_text[kRowFree], sizeof(g_text[0]), "Free Camera  %s", FreeCamera() ? "On" : "Off");
    snprintf(g_text[kRowMovie], sizeof(g_text[0]), "Cutscenes  %s", Movie3D() ? "3D Movie" : "Flat");
    snprintf(g_text[kRowDepth], sizeof(g_text[0]), "3D Strength  %.1f", cfg->GetFloat("cutscene.screen_3d_strength"));
    snprintf(g_text[kRowHud], sizeof(g_text[0]), "HUD  %s", HudOn() ? "On" : "Off");
    snprintf(g_text[kRowHudDist], sizeof(g_text[0]), "HUD Distance  %.1f", cfg->GetFloat("hud.panel_distance"));
    snprintf(g_text[kRowHudSize], sizeof(g_text[0]), "HUD Size  %.1f", cfg->GetFloat("hud.panel_width"));
    snprintf(g_text[kRowHand], sizeof(g_text[0]), "Main Hand  %s", LeftHand() ? "Left" : "Right");
    snprintf(g_text[kRowArea], sizeof(g_text[0]), "Return To Play Area  %s", cfg->GetBool("play.return_to_area") ? "On" : "Off");
    snprintf(g_text[kRowSmooth], sizeof(g_text[0]), "Smooth Cutscenes  %s", cfg->GetBool("cutscene.smooth_audio_clock") ? "On" : "Off");
    snprintf(g_text[kRowReset], sizeof(g_text[0]), "%s", g_reset == Reset::kAsk ? "Press A Again To Reset" :
             g_reset == Reset::kDone ? "Reset Done" : "Reset To Defaults");
    snprintf(g_text[kRowMore], sizeof(g_text[0]), "HUD And Controls");
    snprintf(g_text[kRowBack], sizeof(g_text[0]), "Back");
    snprintf(g_text[kRowClose], sizeof(g_text[0]), "Close (B)");
}

// --- pause-menu hooks ---------------------------------------------------------
void __cdecl HookPrintLine(uint8_t* m, const char* text, int alpha) {
    if (!g_inDraw || m != g_menu) {
        g_realPrint(m, text, alpha);
        return;
    }
    if (g_door == Door::kPause) {  // our rows replace the game's lines one for one
        if (g_printed < kPageLines) g_realPrint(m, g_text[kPages[g_page][g_printed]], alpha);
        ++g_printed;
        return;
    }
    g_realPrint(m, text, alpha);
    ++g_printed;
    if (reinterpret_cast<uintptr_t>(_ReturnAddress()) == g_afterOptions && Enabled()) {
        g_ourLine = g_printed;  // lines before ours
        g_realPrint(m, kEntry, alpha);
        ++g_printed;
    }
}

void __cdecl HookPauseDraw(uint8_t* m) {
    g_menu = m;
    g_lastDraw = time_scale::RealTicks();
    if (g_door == Door::kPause) BuildRows();
    if (g_door == Door::kPause && g_reset != Reset::kIdle && PauseRow() != kRowReset) g_reset = Reset::kIdle;
    g_inDraw = true;
    g_printed = 0;
    if (g_door != Door::kPause) g_ourLine = -1;
    g_realDraw(m);
    if (g_door == Door::kPause) {
        // the draw set the last line from what it printed; the printer skips
        // lines past it, so widen it before adding the rest of the page
        I16(m, kLast) = static_cast<int16_t>(I16(m, kFirst) + kPageLines - 1);
        while (g_printed < kPageLines) g_realPrint(m, g_text[kPages[g_page][g_printed]], 0x80), ++g_printed;
    }
    g_inDraw = false;
}

void __cdecl HookPauseControl(uint8_t* m) {
    if (g_door == Door::kPause) {  // our rows: A acts here; B and left/right come through FilterPad
        if (I32(m, kChosen)) Choose(PageRow(I32(m, kSel)));
        I32(m, kChosen) = 0;
        I32(m, kBackPressed) = 0;
        return;
    }
    if (!Enabled() || g_ourLine < 0 || !I32(m, kChosen) || I32(m, kBackPressed)) {
        if (g_ourLine >= 0 && I32(m, kChosen) && I32(m, kSel) > g_ourLine) {
            // lines below ours: the game counts them one higher than it printed them
            const int sel = I32(m, kSel), sel2 = I32(m, kSel2);
            I32(m, kSel) = sel - 1;
            I32(m, kSel2) = sel2 - 1;
            g_realControl(m);
            if (I32(m, kSel) == sel - 1) I32(m, kSel) = sel;
            if (I32(m, kSel2) == sel2 - 1) I32(m, kSel2) = sel2;
            return;
        }
        g_realControl(m);
        return;
    }
    if (I32(m, kSel) == g_ourLine) {
        I32(m, kChosen) = 0;
        OpenAt(Door::kPause, "pause menu");
        return;
    }
    if (I32(m, kSel) > g_ourLine) {
        const int sel = I32(m, kSel), sel2 = I32(m, kSel2);
        I32(m, kSel) = sel - 1;
        I32(m, kSel2) = sel2 - 1;
        g_realControl(m);
        if (I32(m, kSel) == sel - 1) I32(m, kSel) = sel;
        if (I32(m, kSel2) == sel2 - 1) I32(m, kSel2) = sel2;
        return;
    }
    g_realControl(m);
}

bool SigOk(const uint8_t* p, const uint16_t* sig, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (sig[i] < 0x100 && p[i] != sig[i]) return false;
    return true;
}

bool HookAt(uintptr_t addr, void* detour, void** original, const char* name) {
    MH_STATUS s = MH_CreateHook(reinterpret_cast<void*>(addr), detour, original);
    if (s == MH_OK) s = MH_EnableHook(reinterpret_cast<void*>(addr));
    if (s != MH_OK) LOG_E("vr_options: %s hook failed: %s", name, MH_StatusToString(s));
    return s == MH_OK;
}

}  // namespace

bool Install() {
    if (g_hooked) return true;
    if (!entry::KnownBuild()) {
        LOG_I("vr_options: unknown game build - no pause-menu line (hold View still opens the rows)");
        return false;
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto* print = reinterpret_cast<const uint8_t*>(base + kPrintLineRva);
    const auto* draw = reinterpret_cast<const uint8_t*>(base + kPauseDrawRva);
    const auto* control = reinterpret_cast<const uint8_t*>(base + kPauseControlRva);
    g_afterOptions = base + kAfterOptionsRva;
    if (memcmp(print, kPrintLineSig, sizeof(kPrintLineSig)) != 0 || !SigOk(draw, kPauseDrawSig, 16) ||
        !SigOk(control, kPauseControlSig, 16) ||
        memcmp(reinterpret_cast<const void*>(g_afterOptions - 5), kAfterOptionsSig, sizeof(kAfterOptionsSig)) != 0) {
        LOG_E("vr_options: pause-menu code not as expected - no pause-menu line (hold View still opens the rows)");
        return false;
    }
    if (!HookAt(base + kPrintLineRva, reinterpret_cast<void*>(&HookPrintLine), reinterpret_cast<void**>(&g_realPrint), "PrintLine") ||
        !HookAt(base + kPauseDrawRva, reinterpret_cast<void*>(&HookPauseDraw), reinterpret_cast<void**>(&g_realDraw), "PauseDraw") ||
        !HookAt(base + kPauseControlRva, reinterpret_cast<void*>(&HookPauseControl), reinterpret_cast<void**>(&g_realControl), "PauseControl"))
        return false;
    g_hooked = true;
    LOG_I("vr_options: \"VR Options\" line added to the pause menu (after Options)");
    return true;
}

bool Open() {
    const Door d = g_door.load();
    return d == Door::kOverlay || (d == Door::kPause && PauseShowing());
}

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
        Close("ui.vr_options off");
        lastButtons = pad.wButtons;
        viewSince = 0;
        pad.wButtons &= static_cast<WORD>(~swallow);
        return;
    }
    // the pause menu went away (game resumed) while our rows were in it
    if (g_door == Door::kPause && !PauseShowing()) Close("pause menu gone");
    // --- door 2: hold View for kHoldMs ------------------------------------------
    const bool view = (pad.wButtons & XINPUT_GAMEPAD_BACK) != 0;
    if (view) {
        if (!viewSince) {
            viewSince = now ? now : 1;
            viewUsed = false;
        }
        if (!viewUsed && now - viewSince >= kHoldMs) {
            viewUsed = true;
            if (g_door != Door::kNone) Close("View held");
            else if (PauseShowing() && g_ourLine >= 0) OpenAt(Door::kPause, "View held in the pause menu");
            else OpenAt(Door::kOverlay, "View held");
        }
    } else if (viewSince) {
        if (!viewUsed && g_door == Door::kNone) replayUntil = now + 120;  // a short press is the game's
        viewSince = 0;
    }
    // View is ours while held (we cannot know yet whether it becomes a hold)
    pad.wButtons &= static_cast<WORD>(~XINPUT_GAMEPAD_BACK);
    if (now < replayUntil) pad.wButtons |= XINPUT_GAMEPAD_BACK;

    const Door door = g_door.load();
    const WORD down = static_cast<WORD>(pad.wButtons & ~lastButtons);
    lastButtons = pad.wButtons;
    if (door == Door::kNone) {
        heldDir = heldV = 0;
        pad.wButtons &= static_cast<WORD>(~swallow);
        return;
    }
    int v = 0, dir = 0;
    if ((pad.wButtons & XINPUT_GAMEPAD_DPAD_UP) || pad.sThumbLY > 16000) v = -1;
    if ((pad.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) || pad.sThumbLY < -16000) v = 1;
    if ((pad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) || pad.sThumbLX < -16000) dir = -1;
    if ((pad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) || pad.sThumbLX > 16000) dir = 1;
    // left/right change the row (both doors)
    const int row = CurrentRow();
    if (dir != heldDir) {
        heldDir = dir;
        heldSince = lastRepeat = now;
        if (dir && row >= 0) Change(row, dir);
    } else if (dir && row >= 0 && !IsSwitch(row) && now - heldSince > 400 && now - lastRepeat > 120) {
        lastRepeat = now;
        Change(row, dir);
    }
    if (door == Door::kPause) {
        // up/down and A stay the game's: it moves the cursor and the control hook acts
        if (down & XINPUT_GAMEPAD_B) {
            GoBack("B");
            swallow |= XINPUT_GAMEPAD_B;
        }
        pad.wButtons &= static_cast<WORD>(~(XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT | XINPUT_GAMEPAD_B | swallow));
        pad.sThumbLX = 0;
        return;
    }
    // overlay: up/down choose, A acts, B closes; the game gets nothing
    auto move = [&](int d) {
        const int c = (g_cursor.load() + d + kListLines) % kListLines;
        g_cursor = c;
        if (kList[c] != kRowReset) g_reset = Reset::kIdle;
    };
    if (v != heldV) {
        heldV = v;
        vSince = vRepeat = now;
        if (v) move(v);
    } else if (v && now - vSince > 400 && now - vRepeat > 150) {
        vRepeat = now;
        move(v);
    }
    if (down & XINPUT_GAMEPAD_A) Choose(CurrentRow());
    if (down & XINPUT_GAMEPAD_B) Close("B");
    swallow |= static_cast<WORD>(pad.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B));
    pad = XINPUT_GAMEPAD{};
}

void OnPresent(IDirect3DDevice9* dev) {
    if (g_door.load() != Door::kOverlay) return;
    BuildRows();
    const char* lines[kListLines];
    for (int i = 0; i < kListLines; ++i) lines[i] = g_text[kList[i]];
    osd::DrawMenu(dev, lines, kListLines, g_cursor.load());
}

}  // namespace lhobvr::vr_options
