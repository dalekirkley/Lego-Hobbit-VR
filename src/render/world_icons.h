#pragma once
// HUD icons the game builds in the world, just in front of its own camera (BUG-037).
//
// The portrait that marks a character hidden from view: flat squares 1.0 in front of
// the camera, the same with either lens: GameView draws them as outside VR.
//
// The round "hold B" meter: two thin rings built straight in the
// world, facing the camera, around the button's letter. Measured 2026-12-26:
// outside VR 1.0 in front of the camera, radius 0.0271; with the headset's lens at
// 1.0 x (game's angle / headset's angle), the same radius, and its middle where that
// lens puts it. The letter itself is drawn straight on the screen.
#include <cmath>
namespace lhobvr::world_icons {
struct Lens {
    float fov, hw;  // vertical angle (radians), height / width
    float TanY() const { return std::tan(fov * 0.5f); }
    float TanX() const { return TanY() / hw; }
};
// The game's own camera and lens as a matrix (place * matrix); all of it at one depth.
inline void GameView(const float cam[16], const Lens& game, float out[16]) {
    const float s[4] = {1 / game.TanX(), 1 / game.TanY(), 0.5f, 1};
    const int from[4] = {0, 4, 8, 8};
    for (int c = 0; c < 4; ++c) {
        out[12 + c] = 0;
        for (int k = 0; k < 3; ++k) out[k * 4 + c] = s[c] * cam[from[c] + k], out[12 + c] -= out[k * 4 + c] * cam[12 + k];
    }
}
// Is a square with this world matrix one of them: small, and as far off as they are?
inline bool IsIcon(const float w[16], const float cam[16]) {
    float z = 0;
    for (int k = 0; k < 3; ++k) z += (w[12 + k] - cam[12 + k]) * cam[8 + k];
    const float s = std::hypot(w[4], w[5], w[6]);
    return z > 0.9f && z < 1.1f && s > 0.01f && s < 0.4f;
}
// p: the corners of one ring (a strip: outer, inner, outer, ...); cam: the game's own
// camera (rows: right, up, forward, place). true: out = the matrix (place * matrix)
// that draws it on the HUD where and as big as the game would outside VR.
inline bool MeterMatrix(const float (*p)[3], int n, const float cam[16], const Lens& game, const Lens& used, float out[16]) {
    if (n < 12 || n > 128 || !(game.fov > 0.2f && game.fov < 2.5f && used.fov > 0.2f && used.fov < 2.8f && game.hw > 0.2f && used.hw > 0.2f)) return false;
    auto view = [&](int i, float v[3]) {
        for (int a = 0; a < 3; ++a) {
            v[a] = 0;
            for (int k = 0; k < 3; ++k) v[a] += (p[i][k] - cam[12 + k]) * cam[a * 4 + k];
        }
    };
    // the circle through three outer corners (also right for a part of a ring)
    float a[3], b[3], c[3];
    view(0, a), view((n / 3) & ~1, b), view((2 * n / 3) & ~1, c);
    const float bx = b[0] - a[0], by = b[1] - a[1], cx = c[0] - a[0], cy = c[1] - a[1], d = 2 * (bx * cy - by * cx);
    if (!(std::fabs(d) > 1e-7f)) return false;
    const float bb = bx * bx + by * by, cc = cx * cx + cy * cy;
    const float x = a[0] + (cy * bb - by * cc) / d, y = a[1] + (bx * cc - cx * bb) / d, z = a[2];
    const float r = std::hypot(a[0] - x, a[1] - y);
    if (!(z > 0.2f && z < 2.0f && r > 0.01f && r < 0.1f)) return false;
    float in = 0;
    for (int i = 0; i < n; ++i) {
        float v[3];
        view(i, v);
        const float s = std::hypot(v[0] - x, v[1] - y);
        if (i == 1) in = s;
        if (std::fabs(v[2] - z) > 0.1f * r || std::fabs(s - (i & 1 ? in : r)) > 0.05f * r) return false;
    }
    const float dist = z * used.fov / game.fov;  // how far off it would be outside VR
    const float sx = 1 / (dist * game.TanX()), sy = 1 / (dist * game.TanY());
    const float mx = x / (z * used.TanX()), my = y / (z * used.TanY());  // its middle on the screen
    for (int i = 0; i < 16; ++i) out[i] = 0;
    for (int k = 0; k < 3; ++k) out[k * 4] = sx * cam[k], out[k * 4 + 1] = sy * cam[4 + k];
    for (int k = 0; k < 3; ++k) out[12] -= sx * cam[12 + k] * cam[k], out[13] -= sy * cam[12 + k] * cam[4 + k];
    out[12] += mx - sx * x, out[13] += my - sy * y, out[14] = 0.5f, out[15] = 1;
    return true;
}
}  // namespace lhobvr::world_icons
