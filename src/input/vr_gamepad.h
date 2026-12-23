#pragma once
// VR controllers (from Harry Potter's Stage 3; here since PLAYTEST-2, BUG-007) -> a virtual Xbox gamepad (header-only, unit-tested).
//
// The game only understands a gamepad, so each controller frame from the host
// becomes one XINPUT_GAMEPAD. Right-handed layout (Touch/Index/Steam Frame
// style; the off-hand is the left hand):
//   off-hand stick -> left stick (walk)     dominant stick -> right stick
//   dominant A/B   -> A (jump) / B          off-hand X/Y  -> X / Y (switch)
//   dominant trigger -> RT, off trigger -> LT, dominant grip -> RB, off grip -> LB
//   either menu button -> Start (pause)     stick clicks -> L3 / R3
// Left-handed (input.dominant_hand = left, the default) mirrors every binding
// once, with fear-vr's MirrorInputHandedness: walk on the right stick, A/B on
// the left controller.
//
// Menu mode (input.menu_either_hand, outside gameplay): the off-hand face
// buttons also act as A / B instead of X / Y, and either stick navigates as
// the left stick. PLAYTEST-3 showed the mirrored layout sends a right-hander's
// habit (right lower button to confirm) to X, which menus ignore.
#include <windows.h>
#include <xinput.h>

#include <cmath>

#include "input_state.h"  // fear-vr (MIT): MirrorInputHandedness
#include "protocol.h"

namespace lhobvr::vr_gamepad {

constexpr float kGripOn = 0.6f;

inline SHORT Axis(float v) {
    if (!(v == v)) return 0;
    if (v > 1.0f) v = 1.0f;
    if (v < -1.0f) v = -1.0f;
    return static_cast<SHORT>(std::lround(v * 32767.0f));
}

inline BYTE Trigger(float v) {
    if (!(v == v) || v <= 0.0f) return 0;
    if (v >= 1.0f) return 255;
    return static_cast<BYTE>(std::lround(v * 255.0f));
}

// Snapshot button (input.snapshot_button): left grip held + left stick click.
// Both stick clicks together are the recentre combo, not this.
inline bool SnapshotHeld(const FearVrInputState& s) {
    return (s.buttons & FEARVR_IB_LEFT_STICK) && !(s.buttons & FEARVR_IB_RIGHT_STICK) &&
           s.squeeze[FEARVR_HAND_LEFT] >= kGripOn;
}

// Steam Frame controllers (host reports FEARVR_IF_FRAME_PROFILE): they are a
// split gamepad - left: stick, d-pad, View, bumper; right: stick, A/B/X/Y,
// Menu, bumper. Labelled buttons always do what they say (A is A, View is
// Back, Menu is Start). Right-handed: exactly an Xbox pad. Left-handed: the
// sticks, triggers, grips, bumpers and stick clicks swap sides (walk with the
// right stick) and the left d-pad becomes a second A/B/X/Y diamond
// (down = A, right = B, left = X, up = Y) under the free left thumb.
// input.left_stick_walks: the left controller's stick always walks (the
// sticks never swap sides, whatever the dominant hand).
inline XINPUT_GAMEPAD MapFrame(const FearVrInputState& s, bool leftHanded, bool leftWalks = false) {
    XINPUT_GAMEPAD p{};
    const bool swapSticks = leftHanded && !leftWalks;
    const uint32_t b = s.buttons;
    const int L = leftHanded ? FEARVR_HAND_RIGHT : FEARVR_HAND_LEFT;  // hand feeding the gamepad's left side
    const int R = leftHanded ? FEARVR_HAND_LEFT : FEARVR_HAND_RIGHT;
    p.sThumbLX = Axis(swapSticks ? s.turnX : s.moveX);
    p.sThumbLY = Axis(swapSticks ? s.turnY : s.moveY);
    p.sThumbRX = Axis(swapSticks ? s.moveX : s.turnX);
    p.sThumbRY = Axis(swapSticks ? s.moveY : s.turnY);
    p.bLeftTrigger = Trigger(s.trigger[L]);
    p.bRightTrigger = Trigger(s.trigger[R]);
    const uint32_t bumperL = leftHanded ? FEARVR_IB_RIGHT_BUMPER : FEARVR_IB_LEFT_BUMPER;
    const uint32_t bumperR = leftHanded ? FEARVR_IB_LEFT_BUMPER : FEARVR_IB_RIGHT_BUMPER;
    const uint32_t stickL = swapSticks ? FEARVR_IB_RIGHT_STICK : FEARVR_IB_LEFT_STICK;
    const uint32_t stickR = swapSticks ? FEARVR_IB_LEFT_STICK : FEARVR_IB_RIGHT_STICK;
    if (s.squeeze[L] >= kGripOn || (b & bumperL)) p.wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (s.squeeze[R] >= kGripOn || (b & bumperR)) p.wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if (b & stickL) p.wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
    if (b & stickR) p.wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
    if (b & FEARVR_IB_RIGHT_PRIMARY) p.wButtons |= XINPUT_GAMEPAD_A;
    if (b & FEARVR_IB_RIGHT_SECONDARY) p.wButtons |= XINPUT_GAMEPAD_B;
    if (b & FEARVR_IB_RIGHT_X) p.wButtons |= XINPUT_GAMEPAD_X;
    if (b & FEARVR_IB_RIGHT_Y) p.wButtons |= XINPUT_GAMEPAD_Y;
    if (b & (FEARVR_IB_RIGHT_MENU | FEARVR_IB_LEFT_MENU)) p.wButtons |= XINPUT_GAMEPAD_START;
    if (b & FEARVR_IB_LEFT_VIEW) p.wButtons |= XINPUT_GAMEPAD_BACK;
    const struct { uint32_t bit; WORD pad; WORD diamond; } dpad[] = {
        {FEARVR_IB_LEFT_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_Y},
        {FEARVR_IB_LEFT_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_A},
        {FEARVR_IB_LEFT_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_X},
        {FEARVR_IB_LEFT_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_B},
    };
    for (const auto& d : dpad)
        if (b & d.bit) p.wButtons |= leftHanded ? d.diamond : d.pad;
    return p;
}

inline XINPUT_GAMEPAD Map(FearVrInputState s, bool leftHanded, bool menu = false, bool leftWalks = false) {
    if (s.flags & FEARVR_IF_FRAME_PROFILE) return MapFrame(s, leftHanded, leftWalks);  // labelled buttons: no menu mode needed
    if (leftHanded) {
        const float mx = s.moveX, my = s.moveY, tx = s.turnX, ty = s.turnY;
        fearvr::MirrorInputHandedness(s);  // now RIGHT = dominant hand
        if (leftWalks) s.moveX = mx, s.moveY = my, s.turnX = tx, s.turnY = ty;  // sticks stay put
    }
    XINPUT_GAMEPAD p{};
    p.sThumbLX = Axis(s.moveX);
    p.sThumbLY = Axis(s.moveY);
    p.sThumbRX = Axis(s.turnX);
    p.sThumbRY = Axis(s.turnY);
    const uint32_t b = s.buttons;
    if (b & FEARVR_IB_RIGHT_PRIMARY) p.wButtons |= XINPUT_GAMEPAD_A;
    if (b & FEARVR_IB_RIGHT_SECONDARY) p.wButtons |= XINPUT_GAMEPAD_B;
    if (b & FEARVR_IB_LEFT_PRIMARY) p.wButtons |= menu ? XINPUT_GAMEPAD_A : XINPUT_GAMEPAD_X;
    if (b & FEARVR_IB_LEFT_SECONDARY) p.wButtons |= menu ? XINPUT_GAMEPAD_B : XINPUT_GAMEPAD_Y;
    if (b & (FEARVR_IB_LEFT_MENU | FEARVR_IB_RIGHT_MENU)) p.wButtons |= XINPUT_GAMEPAD_START;
    if (b & FEARVR_IB_LEFT_STICK) p.wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
    if (b & FEARVR_IB_RIGHT_STICK) p.wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
    if (s.squeeze[FEARVR_HAND_LEFT] >= kGripOn) p.wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (s.squeeze[FEARVR_HAND_RIGHT] >= kGripOn) p.wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
    p.bLeftTrigger = Trigger(s.trigger[FEARVR_HAND_LEFT]);
    p.bRightTrigger = Trigger(s.trigger[FEARVR_HAND_RIGHT]);
    if (menu) {
        const auto mag = [](SHORT x, SHORT y) { return static_cast<long>(x) * x + static_cast<long>(y) * y; };
        if (mag(p.sThumbRX, p.sThumbRY) > mag(p.sThumbLX, p.sThumbLY)) p.sThumbLX = p.sThumbRX, p.sThumbLY = p.sThumbRY;
        p.sThumbRX = p.sThumbRY = 0;
    }
    return p;
}

// A real gamepad and the VR controllers together: buttons add up, each
// trigger and stick takes whichever is pushed further.
inline XINPUT_GAMEPAD Merge(const XINPUT_GAMEPAD& a, const XINPUT_GAMEPAD& b) {
    XINPUT_GAMEPAD o = a;
    o.wButtons = static_cast<WORD>(a.wButtons | b.wButtons);
    o.bLeftTrigger = a.bLeftTrigger > b.bLeftTrigger ? a.bLeftTrigger : b.bLeftTrigger;
    o.bRightTrigger = a.bRightTrigger > b.bRightTrigger ? a.bRightTrigger : b.bRightTrigger;
    const auto mag = [](SHORT x, SHORT y) { return static_cast<long>(x) * x + static_cast<long>(y) * y; };
    if (mag(b.sThumbLX, b.sThumbLY) > mag(a.sThumbLX, a.sThumbLY)) o.sThumbLX = b.sThumbLX, o.sThumbLY = b.sThumbLY;
    if (mag(b.sThumbRX, b.sThumbRY) > mag(a.sThumbRX, a.sThumbRY)) o.sThumbRX = b.sThumbRX, o.sThumbRY = b.sThumbRY;
    return o;
}

// Game rumble (two motors) -> controller rumble. Heavy left motor -> off-hand,
// light right motor -> dominant hand; returned as physical FEARVR_HAND_MASK_*.
inline uint32_t RumbleHands(WORD leftMotor, WORD rightMotor, bool leftHanded, float& amplitude) {
    uint32_t off = leftHanded ? FEARVR_HAND_MASK_RIGHT : FEARVR_HAND_MASK_LEFT;
    uint32_t dom = leftHanded ? FEARVR_HAND_MASK_LEFT : FEARVR_HAND_MASK_RIGHT;
    uint32_t mask = 0;
    if (leftMotor) mask |= off;
    if (rightMotor) mask |= dom;
    const WORD m = leftMotor > rightMotor ? leftMotor : rightMotor;
    amplitude = static_cast<float>(m) / 65535.0f;
    return mask;
}

}  // namespace lhobvr::vr_gamepad
