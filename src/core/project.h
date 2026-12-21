#pragma once
#include <cmath>

// Pure maths, unit-tested: where a world point lands in the game's picture.
// cameraWorld: the game's camera world matrix (rows right, up, forward,
// position; D3D row vectors). fovV: vertical field of view in radians.
// hOverW: picture height / width. Out: -1..1 across the picture (x right,
// y up). False if the point is behind the camera.
namespace lhobvr::project {

inline bool ToPicture(const float* w, float fovV, float hOverW, const float p[3], float& x, float& y) {
    const float d[3] = {p[0] - w[12], p[1] - w[13], p[2] - w[14]};
    const float cx = d[0] * w[0] + d[1] * w[1] + d[2] * w[2];
    const float cy = d[0] * w[4] + d[1] * w[5] + d[2] * w[6];
    const float cz = d[0] * w[8] + d[1] * w[9] + d[2] * w[10];
    if (cz <= 0.01f) return false;
    const float tanV = std::tan(fovV * 0.5f);
    const float tanH = tanV / hOverW;
    x = cx / (cz * tanH);
    y = cy / (cz * tanV);
    return true;
}

}  // namespace lhobvr::project
