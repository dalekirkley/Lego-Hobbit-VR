#pragma once
// The game's cinema bars (BUG-033): during a cutscene The Hobbit draws one black
// strip across the top and one across the bottom of the finished picture, straight
// in screen space (-1..1). Measured 2026-12-23: x -1.1..1.1, y 1.1..0.761 and
// -0.755..-1.1, as two triangles each.
#include <algorithm>
#include <cmath>
namespace lhobvr::cinema_bars {
// three corners (x, y) of one of the strip's triangles
inline bool IsBar(const float (&c)[3][2]) {
    const float x0 = std::min({c[0][0], c[1][0], c[2][0]}), x1 = std::max({c[0][0], c[1][0], c[2][0]});
    const float y0 = std::min({c[0][1], c[1][1], c[2][1]}), y1 = std::max({c[0][1], c[1][1], c[2][1]});
    for (const auto& p : c)
        if (!std::isfinite(p[0]) || !std::isfinite(p[1])) return false;
    if (x0 > -0.99f || x1 < 0.99f || x0 < -2.0f || x1 > 2.0f || y1 > 2.0f || y0 < -2.0f) return false;
    const bool top = y1 >= 0.99f && y0 > 0.3f && y0 < 1.0f;
    const bool bottom = y0 <= -0.99f && y1 < -0.3f && y1 > -1.0f;
    return top || bottom;
}
}  // namespace lhobvr::cinema_bars
