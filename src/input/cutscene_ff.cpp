#include "input/cutscene_ff.h"

#include "audio/audio_clock.h"

#include <windows.h>
#include <xinput.h>

#include <cstring>
#include <string>

#include "core/config.h"
#include "core/time_scale.h"
#include "diagnostics/log.h"
#include "input/xinput_hook.h"
#include "render/camera_hook.h"

namespace lhobvr::cutscene_ff {
namespace {

bool g_active = false;
bool g_introOver = false;    // the main menu (or gameplay) has shown since the game started

unsigned g_lastCalls = 0, g_lastCams = 0;
bool g_playSeen = false;  // gameplay seen since the main menu

WORD ButtonMask(const std::string& name) {
    if (name == "b") return XINPUT_GAMEPAD_B;
    if (name == "x") return XINPUT_GAMEPAD_X;
    if (name == "y") return XINPUT_GAMEPAD_Y;
    if (name == "back") return XINPUT_GAMEPAD_BACK;
    if (name == "lb") return XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (name == "rb") return XINPUT_GAMEPAD_RIGHT_SHOULDER;
    return XINPUT_GAMEPAD_A;
}

}  // namespace

void OnPresent() {
    const auto cfg = live_config::Get();
    bool want = false;
    const bool cauldron = camera_hook::InCauldron();  // always false in The Hobbit
    if (cfg->GetBool("cutscene.fast_forward_hold") && xinput_hook::Installed()) {
        // Story cutscenes: the game does not read the pad (PLAYTEST-8f: A held, nothing
        // logged), so its last reading would be stale - read it ourselves.
        static bool noted = false;
        if (xinput_hook::PollIfIdle() && !noted) {
            noted = true;
            LOG_I("cutscene_ff: the game stopped reading the controller (%u views / %u cameras) - reading it for fast-forward",
                  camera_hook::StableCalls(), camera_hook::StableCameras());
        }
        const bool held = (xinput_hook::Buttons() & ButtonMask(cfg->GetString("cutscene.fast_forward_button"))) != 0;
        // story_only (default): every cutscene, seen before or not (user 2026-12-16) - but not the
        // opening intro (before the first main menu), the menus or the loading cauldron.
        want = held && (cfg->GetBool("cutscene.fast_forward_story_only")
                            ? g_introOver && g_playSeen && ((camera_hook::InCutscene() && !cauldron) || camera_hook::InLevelCutscene())
                            : camera_hook::NonInteractive());
        // cutscene.fast_forward_intro (you, 2026-12-21: "game intro still cannot be sped up
        // with A, whereas the main menu screen can"): the opening intro too.
        if (held && !g_introOver && cfg->GetBool("cutscene.fast_forward_intro")) want = true;
    }
    const unsigned calls = camera_hook::StableCalls(), cams = camera_hook::StableCameras();
    if (cams && !camera_hook::InIntro()) g_introOver = true;  // The Hobbit: the main menu (27 records) or later
    // you, 2026-12-21: "it also forwards through the main menu scenes" - the main menu's
    // scenes look like story cutscenes, so nothing fast-forwards between the end of the
    // intro and the first gameplay.
    static unsigned playFrames = 0;  // 2 s of gameplay in a row, so one odd frame doesn't count
    playFrames = (g_introOver && !camera_hook::InCutscene() && !camera_hook::FrontEnd() && !camera_hook::NonInteractive()) ? playFrames + 1 : 0;
    if (playFrames > 144 && !g_playSeen) g_playSeen = true, LOG_I("cutscene_ff: gameplay reached - cutscenes can be fast-forwarded from now on");
    if (calls != g_lastCalls || cams != g_lastCams) {
        g_lastCalls = calls, g_lastCams = cams;
        if (cams) LOG_I("cutscene_ff: game screen pattern %u views / %u cameras (%s)", calls, cams,
                        camera_hook::InCutscene() ? "story cutscene" : camera_hook::FrontEnd() ? "front end" : camera_hook::NonInteractive() ? "pause or other" : "gameplay");
    }
    if (want != g_active) {
        g_active = want;
        LOG_I("cutscene_ff: %s (cameras/frame %u)", want ? "fast-forward ON" : "fast-forward off",
              camera_hook::CamerasLastFrame());
    }
    time_scale::SetHoldScale(want ? cfg->GetFloat("cutscene.fast_forward_speed") : 1.0);
    audio_clock::SetFastForward(want ? cfg->GetFloat("cutscene.fast_forward_speed") : 1.0);  // they follow the sound
}

bool Active() { return g_active; }

}  // namespace lhobvr::cutscene_ff
