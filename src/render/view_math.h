#pragma once
#include <cmath>
#include <initializer_list>
#include <cstring>

// Small matrix helpers for the game's view matrices.
// Convention (confirmed from game memory): Direct3D row-vector, row-major
// 4x4 floats: p_view = p_world * V; rows 0-2 = camera axes in view space,
// row 3 = translation.

namespace lhobvr {

// Move the camera by `units` along world +Y without changing where it looks:
// V' = T(0,-units,0) * V  ->  row3 -= units * row1.
inline void RaiseView(float* v, float units) {
    v[12] -= units * v[4];
    v[13] -= units * v[5];
    v[14] -= units * v[6];
}

// out = a * b (4x4 row-major)
inline void MatMul(float* out, const float* a, const float* b) {
    float r[16];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            r[i * 4 + j] = a[i * 4 + 0] * b[0 * 4 + j] + a[i * 4 + 1] * b[1 * 4 + j] + a[i * 4 + 2] * b[2 * 4 + j] +
                           a[i * 4 + 3] * b[3 * 4 + j];
    for (int k = 0; k < 16; ++k) out[k] = r[k];
}

// Inverse of a rigid transform (rotation rows 0-2 orthonormal + translation row 3).
// Is `cam` the camera `main` seen in a level water surface (what the water
// mirrors is drawn from there)? level: the height of that surface.
inline bool IsWaterMirror(const float* cam, const float* main, float& level) {
    level = 0.5f * (cam[13] + main[13]);
    if (!(cam[13] < main[13] - 0.01f)) return false;
    if (std::fabs(cam[12] - main[12]) > 0.02f || std::fabs(cam[14] - main[14]) > 0.02f) return false;
    if (std::fabs(cam[8] - main[8]) > 0.002f || std::fabs(cam[9] + main[9]) > 0.002f || std::fabs(cam[10] - main[10]) > 0.002f) return false;
    for (int r = 0; r < 8; r += 4) {  // right and up: mirrored too, either way round
        const float d = cam[r] * main[r] - cam[r + 1] * main[r + 1] + cam[r + 2] * main[r + 2];
        if (std::fabs(d) < 0.999f) return false;
    }
    return true;
}
// Is `cam` the player's camera `main` only tilted up or down (looking up with the
// stick, aiming)? The frame's first camera is not tilted, the ones that draw the
// scene are. levelCam/levelMain: both without their tilt, so what is left between
// them is the little they are apart and turned.
inline bool OnlyTilted(const float* cam, const float* main, float* levelCam, float* levelMain) {
    for (int i = 12; i < 15; ++i)
        if (std::fabs(cam[i] - main[i]) > 0.3f) return false;
    for (const float* m : {cam, main})
        if (std::fabs(m[1]) > 0.01f || m[5] < 0.3f) return false;                    // leaning sideways or upside down
    if (cam[0] * main[0] + cam[2] * main[2] < 0.94f) return false;                   // another way round (20 degrees)
    const float side = cam[0] * cam[10] - cam[2] * cam[8], sideMain = main[0] * main[10] - main[2] * main[8];
    if (side <= 0 || sideMain <= 0) return false;
    for (int k = 0; k < 2; ++k) {
        const float* m = k ? main : cam;
        float* out = k ? levelMain : levelCam;
        const float n = std::sqrt(m[0] * m[0] + m[2] * m[2]);
        const float level[16] = {m[0] / n, 0, m[2] / n, 0, 0, 1, 0, 0, -m[2] / n, 0, m[0] / n, 0, m[12], m[13], m[14], 1};
        std::memcpy(out, level, sizeof(level));
    }
    return true;
}
inline void FlipHeight(float* m, float level) {  // the same camera seen in the surface
    for (int r = 0; r < 12; r += 4) m[r + 1] = -m[r + 1];
    m[13] = 2.0f * level - m[13];
}
// That camera for another view of the same scene (an eye): the eye's own mirror
// image, turned the way round the game keeps its mirror cameras.
inline void WaterMirrorOf(float* out, const float* cam, const float* main, const float* view, float level) {
    float seen[16];
    memcpy(seen, main, sizeof(seen));
    FlipHeight(seen, level);
    memcpy(out, view, 16 * sizeof(float));
    FlipHeight(out, level);
    for (int r = 0; r < 12; r += 4)
        if (cam[r] * seen[r] + cam[r + 1] * seen[r + 1] + cam[r + 2] * seen[r + 2] < 0.0f)
            for (int i = 0; i < 3; ++i) out[r + i] = -out[r + i];
}

inline void InvertRigid(float* out, const float* m) {
    float r[16] = {m[0], m[4], m[8], 0, m[1], m[5], m[9], 0, m[2], m[6], m[10], 0, 0, 0, 0, 1};
    for (int j = 0; j < 3; ++j) r[12 + j] = -(m[12] * r[0 + j] + m[13] * r[4 + j] + m[14] * r[8 + j]);
    for (int k = 0; k < 16; ++k) out[k] = r[k];
}

// True for the game's "local" cameras used by HUD 3D elements (portraits,
// hearts): an unrotated camera world matrix sitting within 2 units of the
// origin. Seen in every state (title, menus, loading, cutscene, gameplay);
// every other BuildView call in a frame uses the main scene camera.
inline bool IsLocalCamera(const float* w) {
    static const float kIdentity[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    for (int k = 0; k < 12; ++k) {
        const float d = w[k] - kIdentity[k];
        if (d > 1e-4f || d < -1e-4f) return false;
    }
    return w[12] * w[12] + w[13] * w[13] + w[14] * w[14] < 4.0f;
}

}  // namespace lhobvr
