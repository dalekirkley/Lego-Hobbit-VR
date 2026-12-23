// render.steady_reflections (BUG-027): a small change to The Hobbit's mirroring
// pixel shaders (Direct3D 9, ps_3_0). Pure logic, unit tested.
//
// Every shader that reads the scene's surround picture has exactly one
// "normalise(-place)", place = the surface relative to the eye (checked on all
// 1246 with a cube and 30 with a flat picture, 2026-12-22). It gives the direction to the viewer. Adding
// an offset there, and only there, moves the viewer for mirroring and shine; fog,
// depth, lamps and shadows keep the eye's real place. Water you can see into also
// uses that direction to look through its surface, so there the offset one is only
// made for the last step, "dp3 f, view, normal; mad view, normal, -f, view".
// The passes that add sun, moon and lamp light to the finished picture have the same
// "normalise(-place)" for the glare on wet and shiny ground.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace lhobvr::shader_scan {

inline constexpr uint32_t kEnd = 0x0000FFFF;
inline constexpr size_t kMax = 65536;
inline constexpr uint32_t kOffsetConst = 223;  // the game's shaders use c0..c56 here

// tokens up to and including the end token; 0 = not understood
inline size_t Length(const uint32_t* code) {
    size_t n = 1;
    while (n < kMax && code[n] != kEnd)
        n += (code[n] & 0xFFFF) == 0xFFFE ? 1 + ((code[n] >> 16) & 0x7FFF) : 1 + ((code[n] >> 24) & 0x0F);
    return n < kMax ? n + 1 : 0;
}

// Does the text appear in the shader's constant table (its names)?
inline bool HasName(const uint32_t* code, size_t tokens, const char* name) {
    const char* b = reinterpret_cast<const char*>(code);
    const size_t len = tokens * 4, k = std::strlen(name);
    for (size_t i = 0; i + k <= len; ++i)
        if (b[i] == name[0] && std::memcmp(b + i, name, k) == 0) return true;
    return false;
}

inline int RegType(uint32_t t) { return static_cast<int>(((t >> 28) & 7) | ((t >> 8) & 0x18)); }

enum class Shift { None, Surface, Light };

// out = the shader with "place + c223" in its one normalise(-place).
// None = not such a shader, or not the expected shape: use the original.
inline Shift ShiftViewer(const uint32_t* code, std::vector<uint32_t>& out) {
    out.clear();
    if (code[0] != 0xFFFF0300) return Shift::None;  // ps_3_0
    const size_t n = Length(code);
    if (!n) return Shift::None;
    const bool light = HasName(code, n, "g_SceneDepthTex") && HasName(code, n, "g_NormalsTex") && HasName(code, n, "g_AlbedoTex");
    if (!light && !HasName(code, n, "nvmap_sampler")) return Shift::None;
    const int from = light ? 0 : 1;  // the place is worked out (temporary register) or handed over (input)
    const bool seeThrough = HasName(code, n, "depthBuffer_sampler");
    size_t at = 0;
    int found = 0;
    uint32_t used = 0;
    for (size_t i = 1; i + 1 < n;) {
        const uint32_t op = code[i] & 0xFFFF;
        if (op == 0xFFFE) {
            i += 1 + ((code[i] >> 16) & 0x7FFF);
            continue;
        }
        const size_t len = (code[i] >> 24) & 0x0F;
        if (op != 31 && op != 81 && op != 48 && op != 47)  // dcl, def, defi, defb hold plain numbers
            for (size_t k = 1; k <= len; ++k) {
                const uint32_t t = code[i + k];
                if (!(t & 0x80000000)) continue;
                if (RegType(t) == 0 && (t & 0x7FF) < 32) used |= 1u << (t & 0x7FF);
                if (RegType(t) == 2 && (t & 0x7FF) == kOffsetConst) return Shift::None;
            }
        if (op == 36 && len == 2 && RegType(code[i + 2]) == from && (code[i + 2] >> 24 & 0xF) == 1) ++found, at = i;
        i += 1 + len;
    }
    int spare = 31;
    while (spare >= 0 && (used >> spare & 1)) --spare;
    if (found != 1 || spare < 0) return Shift::None;
    const uint32_t place = code[at + 2];
    const uint32_t nrm[2] = {code[at], code[at + 1]};
    size_t rest = at + 3;
    if (seeThrough) {
        const uint32_t view = code[at + 1] & 0x7FF;
        auto reads = [&](size_t i, size_t k) { return RegType(code[i + k]) == 0 && (code[i + k] & 0x7FF) == view; };
        size_t dot = 0, mirror = 0;
        for (size_t i = at + 3; i + 1 < n && !mirror; i += 1 + ((code[i] >> 24) & 0x0F)) {
            const uint32_t op = code[i] & 0xFFFF;
            const size_t len = (code[i] >> 24) & 0x0F;
            if (op == 8 && len == 3 && (reads(i, 2) || reads(i, 3))) dot = i;
            if (len >= 2 && op != 41 && op != 45 && reads(i, 1) && (code[i + 1] >> 16 & 7) == 7) {
                if (op != 4 || !reads(i, 4)) return Shift::None;
                mirror = i;
            }
        }
        if (!mirror || !dot) return Shift::None;
        at = rest = dot;
    }
    out.reserve(n + 7);
    out.insert(out.end(), code, code + at);
    out.push_back(0x03000002);                              // add  spare.xyz, place, c223
    out.push_back(0x80070000u | static_cast<uint32_t>(spare));
    out.push_back(place & ~0x0F000000u);
    out.push_back(0xA0E40000u | kOffsetConst);
    out.push_back(nrm[0]);                                  // nrm  as before, of -spare
    out.push_back(nrm[1]);
    out.push_back(0x81E40000u | static_cast<uint32_t>(spare));
    out.insert(out.end(), code + rest, code + n);
    return light ? Shift::Light : Shift::Surface;
}

}  // namespace lhobvr::shader_scan
