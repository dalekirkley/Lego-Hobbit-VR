#pragma once
// Developer fast-forward: scales the game's clock (QueryPerformanceCounter,
// GetTickCount) by `dev.time_scale` so cutscenes/travel play faster during
// automated tests. Installed only when `dev.fast_forward` is on. Never for play:
// a scaled clock would also speed up head tracking once VR is in.
#include <cstdint>

namespace lhobvr::time_scale {

// Installed when dev.fast_forward or cutscene.fast_forward_hold is on (needs game restart).
bool Install();
void OnPresent();  // applies dev.time_scale (developer) or the hold-to-fast-forward speed
// Player fast-forward (cutscene_ff): 1 = normal; overrides dev.time_scale while > 1.
void SetHoldScale(double s);
// After the real Present returns: a new game frame starts. even (3D only,
// vr.even_frame_clock): this frame starts exactly one average frame time after
// the last one, whatever Present waited for.
void FrameBoundary(bool even);
// vr.headset_clock: before FrameBoundary - when the coming frame's picture will
// be shown (ns, 0 = unknown) and the shortest step the frame after can take.
void SetNextDisplay(uint64_t displayNs, uint64_t minNextNs);
// Game time (QPC ticks, as the game sees them) at the start of the current
// frame - even steps while the even clock runs. QPC frequency in *freq.
// diagnostics.motion_trace: how the last frame boundary chose its step
struct StepInfo {
    bool byDisplay = false, clamped = false;
    double dispStepMs = 0, stepMs = 0, aheadMs = 0, applied = 1;
    uint64_t dispNs = 0, lastDispNs = 0;
};
StepInfo LastStep();
int64_t GameFrameStart(int64_t* freq = nullptr);
// The game-clock speed in effect now (1 = normal).
double Applied();
// Real (unscaled) clocks for the mod's own timing - table smoothing, combos.
int64_t RealQpc();
uint32_t RealTicks();

// Pure maths, unit-tested: a clock that runs `scale` times faster than `real`
// from the anchor point onwards, and never jumps when the scale changes.
struct Clock {
    int64_t realBase = 0, scaledBase = 0;
    double scale = 1.0;
    int64_t At(int64_t real) const {
        return scaledBase + static_cast<int64_t>(static_cast<double>(real - realBase) * scale);
    }
    void SetScale(int64_t realNow, double s) {
        scaledBase = At(realNow);
        realBase = realNow;
        scale = s;
    }
};

}  // namespace lhobvr::time_scale
