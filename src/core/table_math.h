#pragma once
// Tabletop view math (Stage 1). Pure functions, unit-tested; no game access.
//
// Game coordinates: Direct3D left-handed, +Y up. A camera "world matrix" is
// row-major 4x4: row0 = right, row1 = up, row2 = forward, row3 = position.
// Yaw is the heading about +Y: forward = (sin yaw, 0, cos yaw).
//
// Table space: metres, origin at the table centre on its surface, axes turned
// by the table's yaw. The game world sits on the table shrunk by `scale`
// (metres per game unit; 0.1 makes a minifig ~4 cm, like real LEGO).
#include <cmath>

namespace lhobvr::table {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};

inline Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 Mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Len(Vec3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }

// Heading of a camera world matrix (from its forward row).
inline float YawOf(const float* camWorld) { return std::atan2(camWorld[8], camWorld[10]); }

// Turn a horizontal vector by `yaw` (same rotation that turns +Z into forward(yaw)).
inline Vec3 RotateYaw(Vec3 v, float yaw) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    return {v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
}

// Camera world matrix from heading, pitch (positive = looking down) and position.
inline void CameraWorld(float* out, float yaw, float pitch, Vec3 pos) {
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    const float m[16] = {cy,      0,     -sy,     0,  // right
                         sy * sp, cp,    cy * sp, 0,  // up
                         sy * cp, -sp,   cy * cp, 0,  // forward
                         pos.x,   pos.y, pos.z,   1};
    for (int k = 0; k < 16; ++k) out[k] = m[k];
}

// Where a viewer's head (position in table metres, heading relative to the
// table, pitch) puts the game camera.
inline void TableCamera(float* out, Vec3 anchor, float tableYaw, float scale, Vec3 headM, float headYaw, float headPitch) {
    const Vec3 offsetUnits = Mul(RotateYaw(headM, tableYaw), 1.0f / scale);
    CameraWorld(out, tableYaw + headYaw, headPitch, Add(anchor, offsetUnits));
}

// ---- Headset (Stage 2) ------------------------------------------------------
// OpenXR poses are right-handed (x right, y up, z toward the viewer, camera
// looks down -z). The game is left-handed (camera looks down +z). Mirroring z
// converts between them.

// An OpenXR position (metres) in the game's left-handed axes.
inline Vec3 XrToLh(float x, float y, float z) { return {x, y, -z}; }

// An OpenXR orientation (unit quaternion x,y,z,w) as left-handed camera axes:
// rows[0..2] = right, rows[3..5] = up, rows[6..8] = forward (look direction).
inline void XrQuatToLhAxes(float qx, float qy, float qz, float qw, float* rows) {
    const float c0[3] = {1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy + qw * qz), 2 * (qx * qz - qw * qy)};
    const float c1[3] = {2 * (qx * qy - qw * qz), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz + qw * qx)};
    const float c2[3] = {2 * (qx * qz + qw * qy), 2 * (qy * qz - qw * qx), 1 - 2 * (qx * qx + qy * qy)};
    const float r[9] = {c0[0], c0[1], -c0[2], c1[0], c1[1], -c1[2], -c2[0], -c2[1], c2[2]};
    for (int k = 0; k < 9; ++k) rows[k] = r[k];
}

// Where the table sits in the room (left-handed metres): its centre and the
// heading that points "away from the viewer" across it.
struct RoomTable {
    Vec3 center;
    float yaw = 0.0f;
};

// Place the table in front of a seated head: `distance` metres ahead along the
// head's heading and `height` metres below it (same numbers as the flat preview).
inline RoomTable PlaceTable(Vec3 headLh, const float* headAxes, float distance, float height) {
    RoomTable t;
    t.yaw = std::atan2(headAxes[6], headAxes[8]);
    t.center = Add(headLh, RotateYaw({0.0f, -height, distance}, t.yaw));
    return t;
}

// Game camera world matrix for one eye: the eye's room pose is taken relative
// to the table, shrunk to game units, and laid onto the game world at `anchor`
// with the table's game heading `tableYaw`.
inline void EyeCamera(float* out, Vec3 anchor, float tableYaw, float scale, const RoomTable& room, Vec3 eyeLh,
                      const float* eyeAxes) {
    const float a = tableYaw - room.yaw;
    const Vec3 pos = Add(anchor, Mul(RotateYaw(Sub(eyeLh, room.center), a), 1.0f / scale));
    for (int r = 0; r < 3; ++r) {
        const Vec3 axis = RotateYaw({eyeAxes[r * 3], eyeAxes[r * 3 + 1], eyeAxes[r * 3 + 2]}, a);
        out[r * 4 + 0] = axis.x;
        out[r * 4 + 1] = axis.y;
        out[r * 4 + 2] = axis.z;
        out[r * 4 + 3] = 0.0f;
    }
    out[12] = pos.x;
    out[13] = pos.y;
    out[14] = pos.z;
    out[15] = 1.0f;
}

// Rotation taking a direction given in camera A's axes (x right, y up, z
// forward) into camera B's axes, as a quaternion (x, y, z, w) for v' = q v q*.
// a, b: camera world matrices (rows 0-2 right, 4-6 up, 8-10 forward).
inline void RelativeQuat(const float* a, const float* b, float* q) {
    float m[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            m[i][j] = b[i * 4] * a[j * 4] + b[i * 4 + 1] * a[j * 4 + 1] + b[i * 4 + 2] * a[j * 4 + 2];
    const float t = m[0][0] + m[1][1] + m[2][2];
    if (t > 0.0f) {
        const float r = std::sqrt(1.0f + t) * 2.0f;
        q[3] = 0.25f * r, q[0] = (m[2][1] - m[1][2]) / r, q[1] = (m[0][2] - m[2][0]) / r, q[2] = (m[1][0] - m[0][1]) / r;
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const float r = std::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2.0f;
        q[3] = (m[2][1] - m[1][2]) / r, q[0] = 0.25f * r, q[1] = (m[0][1] + m[1][0]) / r, q[2] = (m[0][2] + m[2][0]) / r;
    } else if (m[1][1] > m[2][2]) {
        const float r = std::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2.0f;
        q[3] = (m[0][2] - m[2][0]) / r, q[0] = (m[0][1] + m[1][0]) / r, q[1] = 0.25f * r, q[2] = (m[1][2] + m[2][1]) / r;
    } else {
        const float r = std::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2.0f;
        q[3] = (m[1][0] - m[0][1]) / r, q[0] = (m[0][2] + m[2][0]) / r, q[1] = (m[1][2] + m[2][1]) / r, q[2] = 0.25f * r;
    }
}

// The same camera held level: its heading only, no pitch or roll (BUG-025).
inline void LevelCamera(const float* game, float* out) {
    const float yaw = std::atan2(game[8], game[10]), s = std::sin(yaw), c = std::cos(yaw);
    const float m[16] = {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, game[12], game[13], game[14], 1};
    for (int i = 0; i < 16; ++i) out[i] = m[i];
}
// How far a camera looks up (+) or down (-), radians.
inline float PitchOf(const float* game) { return std::atan2(game[9], std::sqrt(game[8] * game[8] + game[10] * game[10])); }

// Rotate v by unit quaternion q (same formula as the host's fade shader).
inline Vec3 RotateByQuat(const float* q, Vec3 v) {
    const Vec3 u{q[0], q[1], q[2]};
    auto cross = [](Vec3 a, Vec3 b) { return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    const Vec3 t = Add(cross(u, v), Mul(v, q[3]));
    return Add(v, Mul(cross(u, t), 2.0f));
}

// The game's lens from an OpenXR field of view (angles in radians, left/down
// negative): vertical FOV and height/width ratio of the view. Symmetric views
// only (the host sends symmetric ones); returns false for nonsense input.
inline bool LensFromFov(float left, float right, float up, float down, float& fovV, float& hOverW) {
    const float halfH = 0.5f * (right - left), halfV = 0.5f * (up - down);
    if (!(halfH > 0.1f && halfH < 1.5f && halfV > 0.1f && halfV < 1.5f)) return false;
    fovV = 2.0f * halfV;
    hOverW = std::tan(halfV) / std::tan(halfH);
    return true;
}

// Move the table anchor toward the followed character.
//   speed 0 = never follow, 1 = fastest (rate 10/s); the anchor only moves
//   once the character is more than `deadzone` units away from it, and jumps
//   straight there (no glide) when it is more than `snap` units away or not
//   yet set. Returns true when it jumped.
inline bool Follow(Vec3& anchor, bool& valid, Vec3 target, float dt, float speed, float deadzone, float snap) {
    const Vec3 d = Sub(target, anchor);
    const float len = Len(d);
    if (!valid || len > snap) {
        anchor = target;
        valid = true;
        return true;
    }
    if (speed <= 0.0f || len <= deadzone) return false;
    const Vec3 goal = Sub(target, Mul(d, deadzone / len));
    const float k = 1.0f - std::exp(-10.0f * speed * dt);
    anchor = Add(anchor, Mul(Sub(goal, anchor), k));
    return false;
}

// Turn the movement stick so "push forward" means away from the viewer on the
// table rather than away from the (hidden) game camera. The game reads the
// stick relative to its own camera heading `gameYaw`.
inline void RotateStick(float sx, float sy, float tableYaw, float gameYaw, float& ox, float& oy) {
    const float a = tableYaw - gameYaw, c = std::cos(a), s = std::sin(a);
    ox = sx * c + sy * s;
    oy = -sx * s + sy * c;
}

}  // namespace lhobvr::table
