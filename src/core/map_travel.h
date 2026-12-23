// table.map_travel_screen (BUG-022): choosing a place on the game's map closes
// the map and then flies the character there (or loads the new area). The game
// counts that as normal play, so it showed in 3D. This decides, from the moment
// the map closes, whether the flat screen should stay up. Pure logic, unit tested.
//
// Measured 2026-12-22 (17:58:12, 17:59:50): play in the open world builds 35
// cameras, the map 27, the flight and the wait before loading 28 until arrival.
// The character jumps ~35 units as the flight starts, flies at 5-40 units/s for
// 26 s with one slow moment (2.3 units/s for half a second), then lands.
#pragma once
#include <cmath>
#include <cstdlib>

namespace lhobvr::map_travel {

struct State {
    bool mapWas = false, on = false, flying = false, haveLast = false;
    int playCams = 0;  // cameras in normal play before the map opened
    int mapCams = 0;
    float t = 0.0f, slow = 0.0f, last[3] = {}, start[3] = {}, winPos[3] = {}, winT = 0.0f, speed = 0.0f, held = 0.0f;
};

enum class End { None, Closed, Arrived, Loading, Timeout };
inline const char* EndText(End e) {
    switch (e) {
        case End::Closed: return "the map was only closed";
        case End::Arrived: return "arrived";
        case End::Loading: return "the new area is loading";
        case End::Timeout: return "waited long enough";
        default: return "";
    }
}

inline float Dist(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}

// Once per frame. cams: cameras per frame, settled (0.2 s). gameHolds: menu,
// cutscene or loading. pos: the character, or null. Returns why it ended, if it did.
inline End Update(State& s, bool mapOpen, int cams, bool gameHolds, const float* pos, float dt) {
    End end = End::None;
    if (mapOpen) {
        s.on = false;
        s.mapWas = true;
        s.mapCams = cams;
    } else if (s.mapWas) {
        s.mapWas = false;
        s.on = true;
        s.flying = s.haveLast = false;
        s.t = s.slow = s.winT = s.speed = s.held = 0.0f;
        s.mapCams = cams;
    } else if (!s.on && !gameHolds && cams > 0) {
        s.playCams = cams;
    }
    if (!s.on) {
        if (pos) for (int i = 0; i < 3; ++i) s.last[i] = pos[i];
        s.haveLast = pos != nullptr;
        return end;
    }

    s.t += dt;
    if (pos) {
        if (!s.haveLast) {
            for (int i = 0; i < 3; ++i) s.start[i] = s.winPos[i] = pos[i];
            s.haveLast = true;
        }
        if (!s.flying && Dist(pos, s.start) > 10.0f) s.flying = true;
        s.winT += dt;
        if (s.winT >= 0.25f) {
            s.speed = Dist(pos, s.winPos) / s.winT;
            s.slow = s.speed < 4.0f ? s.slow + s.winT : 0.0f;
            for (int i = 0; i < 3; ++i) s.winPos[i] = pos[i];
            s.winT = 0.0f;
        }
    }
    const bool camsTell = s.playCams > 0 && std::abs(s.mapCams - s.playCams) > 1;
    s.held = gameHolds ? s.held + dt : 0.0f;
    if (gameHolds) {
        // loading: the event screen takes over after 0.8 s
        if (s.held > 1.5f) end = End::Loading;
    } else if (camsTell && std::abs(cams - s.playCams) <= 1) {
        end = s.flying ? End::Arrived : End::Closed;
    } else if (s.flying) {
        if (s.slow >= 1.25f) end = End::Arrived;
        else if (s.t > 120.0f) end = End::Timeout;
    } else if (s.t > (camsTell ? 8.0f : 0.4f)) {
        end = camsTell ? End::Timeout : End::Closed;
    }
    if (end != End::None) s.on = false;
    return end;
}

}  // namespace lhobvr::map_travel
