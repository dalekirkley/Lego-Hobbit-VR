#pragma once
// Tiny "button press script" used by developer tools to drive the game through
// the gamepad hook (menus, cutscene skips) without anyone at the keyboard.
//
// Syntax: tokens separated by spaces, commas, semicolons or newlines.
//   a  b  x  y  start  back  up  down  left  right  lb  rb  ls  rs
//   lup ldown lleft lright   left thumbstick fully pushed that way (walk)
//   a+b          press together
//   start:400    hold for 400 ms (default 120 ms)
//   y:900~       the next step follows at once: buttons in both stay held
//   wait:1500    pause 1500 ms (every press is also followed by a 150 ms gap)
// Unknown tokens make Parse fail (error names the token).
#include <cstdint>
#include <string>
#include <vector>

namespace lhobvr::press {

struct Step {
    uint32_t buttons = 0;  // XINPUT_GAMEPAD_* mask (low 16 bits) + kStick* bits; 0 = wait
    uint32_t ms = 0;
};

bool Parse(const std::string& text, std::vector<Step>& out, std::string& error);

uint32_t TotalMs(const std::vector<Step>& steps);

// Buttons held at `elapsedMs` after the script started (0 when finished or waiting).
uint32_t ButtonsAt(const std::vector<Step>& steps, uint32_t elapsedMs);

uint32_t ButtonMask(const std::string& name);  // 0 if unknown

constexpr uint32_t kStickUp = 0x10000, kStickDown = 0x20000, kStickLeft = 0x40000, kStickRight = 0x80000;
constexpr uint32_t kDefaultHoldMs = 120;
constexpr uint32_t kGapMs = 150;

}  // namespace lhobvr::press
