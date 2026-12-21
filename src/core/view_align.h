#pragma once
// Stage 4 (flag table.align_to_game_camera): turn the table so the viewer looks
// at the scene from the game's own camera direction whenever that direction is
// "authored" - on entering a new area, when the game takes control away from
// the player (cutscenes, scripted events) and when it gives it back, and at
// every camera cut inside a cutscene.
//
// Comfort rule: the table never rotates smoothly under the viewer (a turning
// world causes nausea). It waits until the game camera has settled, then
// changes heading in one step, like a scene cut or a snap turn.
//
// Pure logic (no game or D3D access) so the unit tests can drive it.
#include <cmath>

#include "core/table_math.h"

namespace lhobvr::view_align {

constexpr float kPi = 3.14159265f;
constexpr float kDeg = kPi / 180.0f;
constexpr float kCutYaw = 25.0f * kDeg;    // heading change in one frame = camera cut
constexpr float kCutMove = 4.0f;           // camera moved this many game units in one frame = cut
constexpr float kDriftYaw = 35.0f * kDeg;  // cutscene pan this far from the table heading: re-align
constexpr float kSteadyYawRate = 5.0f * kDeg;  // per second: the camera counts as still below this
constexpr float kSteadyMoveRate = 0.5f;          // game units per second
constexpr float kSettleS = 0.25f;          // still this long = settled
constexpr float kMaxWaitS = 1.5f;          // align anyway after this long
constexpr float kMinSnap = 3.0f * kDeg;    // smaller differences are not worth a cut

// Shortest signed angle from b to a, in (-pi, pi].
inline float AngleDiff(float a, float b) {
    float d = std::fmod(a - b, 2.0f * kPi);
    if (d > kPi) d -= 2.0f * kPi;
    if (d <= -kPi) d += 2.0f * kPi;
    return d;
}

// BuildView pattern (calls per frame, cameras) of a story cutscene: 14/7 or
// 12/7. Not the pause menu (17/7), menus (16/7), loading (16/10), title
// (10-11/5) or gameplay (14+ cameras). D-006 + 2026-12-12 logs.
inline bool IsCutscenePattern(unsigned calls, unsigned cams) {
    return cams != 0 && cams <= 7 && calls >= 12 && calls <= 15;
}

// The spinning-cauldron loading screen draws like a short cutscene (12 views, 7
// cameras) but always follows the 5-camera loading screen (10 views); story
// cutscenes are 14 views (logs 2026-12-16..19, photographed 2026-12-19). Feed it
// the stable pattern every frame; true while the cauldron shows.
struct CauldronTracker {
    bool from5 = false;
    bool Update(unsigned calls, unsigned cams) {
        if (cams == 0) return false;
        if (cams <= 5) from5 = true;
        else if (!(cams <= 7 && calls >= 12 && calls <= 13)) from5 = false;
        return from5 && cams > 5;
    }
};

// The intros after the game starts (studio logos and the potions class scene):
// 10-11 views / 5 cameras until the main menu (16 / 7) or gameplay first shows.
// Later 10 / 5 screens are black loading screens. Feed it the stable pattern
// every frame; true while an intro shows.
struct IntroTracker {
    bool over = false;
    bool Update(unsigned calls, unsigned cams) {
        if (cams > 5) over = true;
        return !over && cams != 0 && calls >= 10 && calls <= 11;
    }
};

enum class Reason { None, NewArea, ControlTaken, ControlBack, CameraCut, Drift };

inline const char* ReasonText(Reason r) {
    switch (r) {
        case Reason::NewArea: return "new area";
        case Reason::ControlTaken: return "game took control (cutscene)";
        case Reason::ControlBack: return "control back to the player";
        case Reason::CameraCut: return "cutscene camera cut";
        case Reason::Drift: return "cutscene camera turned";
        default: return "-";
    }
}

struct State {
    bool init = false;
    bool nonInteractive = false;
    float lastYaw = 0.0f;
    table::Vec3 lastPos{};
    float steadyS = 0.0f;
    Reason pending = Reason::None;  // waiting for the camera to settle
    float pendingS = 0.0f;
};

// One frame. gameYaw/camPos: the game camera; nonInteractive: the game has
// taken control (cutscene); jumped: the table just jumped to a new place.
// Returns the reason when the table heading should change to `gameYaw` now.
inline Reason Update(State& s, float gameYaw, table::Vec3 camPos, bool nonInteractive, bool jumped, float tableYaw,
                     float dt) {
    if (!s.init) {
        s.init = true;
        s.nonInteractive = nonInteractive;
        s.lastYaw = gameYaw;
        s.lastPos = camPos;
        if (jumped) s.pending = Reason::NewArea, s.pendingS = 0.0f;  // the first placement is a new area too
        return Reason::None;
    }
    const float dYaw = std::fabs(AngleDiff(gameYaw, s.lastYaw));
    const float dPos = table::Len(table::Sub(camPos, s.lastPos));
    s.lastYaw = gameYaw;
    s.lastPos = camPos;
    const bool still = dt > 0.0f && dYaw < kSteadyYawRate * dt && dPos < kSteadyMoveRate * dt;
    s.steadyS = still ? s.steadyS + dt : 0.0f;

    Reason trigger = Reason::None;
    if (jumped) trigger = Reason::NewArea;
    if (nonInteractive != s.nonInteractive) {
        s.nonInteractive = nonInteractive;
        trigger = nonInteractive ? Reason::ControlTaken : Reason::ControlBack;
    } else if (nonInteractive && (dYaw > kCutYaw || dPos > kCutMove)) {
        trigger = Reason::CameraCut;
    }
    if (trigger != Reason::None) {
        s.pending = trigger;
        s.pendingS = 0.0f;
    } else if (s.pending == Reason::None && nonInteractive &&
               std::fabs(AngleDiff(gameYaw, tableYaw)) > kDriftYaw) {
        s.pending = Reason::Drift;
        s.pendingS = 0.0f;
    }
    if (s.pending == Reason::None) return Reason::None;
    s.pendingS += dt;
    if (s.steadyS < kSettleS && s.pendingS < kMaxWaitS) return Reason::None;
    const Reason r = s.pending;
    s.pending = Reason::None;
    return std::fabs(AngleDiff(gameYaw, tableYaw)) >= kMinSnap ? r : Reason::None;
}

}  // namespace lhobvr::view_align
