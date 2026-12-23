// table.camp_screen (BUG-026): "Change the time of day?" at a campsite plays a
// 26 s scene. The game counts it as normal play, so it showed in 3D. Measured
// 2026-12-22 (two runs): while the question is still up, the character is put on
// a small set near the world's origin, stands there, and goes back afterwards.
// Being put on that exact spot from far away is the sign. Pure logic, unit tested.
#pragma once
#include <cmath>

namespace lhobvr::camp_scene {

inline constexpr float kSet[3] = {3.6f, -19.7f, -5.3f};

struct State {
    bool on = false, havePlay = false;
    float play[3] = {};  // the character's last place in normal play
    float t = 0.0f;
};

inline float Dist(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}

// Once per frame. pos: the character, or null. Returns whether the scene is on.
inline bool Update(State& s, const float* pos, float dt) {
    if (!pos) {
        s.on = s.havePlay = false;
        return false;
    }
    const bool atSet = Dist(pos, kSet) < 2.0f;
    if (s.on) {
        s.t += dt;
        if (!atSet || s.t > 120.0f) s.on = false;
    } else if (atSet && s.havePlay && Dist(s.play, kSet) > 30.0f) {
        s.on = true;
        s.t = 0.0f;
    }
    if (!s.on) {
        for (int i = 0; i < 3; ++i) s.play[i] = pos[i];
        s.havePlay = true;
    }
    return s.on;
}

}  // namespace lhobvr::camp_scene
