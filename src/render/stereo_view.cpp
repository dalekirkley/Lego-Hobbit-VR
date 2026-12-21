#include "render/stereo_view.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <string>

#include "core/config.h"
#include "core/entry.h"
#include "core/table_math.h"
#include "core/time_scale.h"
#include "diagnostics/log.h"
#include "render/camera_hook.h"
#include "vr/xr_bridge.h"

namespace lhobvr::stereo_view {
namespace {

SRWLOCK g_lock = SRWLOCK_INIT;
bool g_active = false, g_viewOk = false, g_lensOk = false;
float g_view[16];
float g_fov = 0.0f, g_hw = 0.0f;
std::atomic<int> g_frameEye{-1};
std::atomic<bool> g_recenterAsked{false};

table::RoomTable g_headRef;  // the head pose that sits at the game camera
bool g_headRefOk = false;
uint32_t g_headRefGen = 0;

// A scene camera seen in several frames in a row = gameplay (or a cutscene,
// which in this stage is shown in 3D too); none for several frames = menus,
// logos, loading. Counted in frames so one odd frame does not flip the view.
int g_sceneFrames = 0, g_noSceneFrames = 0;
bool g_scene = false;

// Recenter: the controller combo (later stage) or the file `lhobvr_recenter`.
bool RecenterRequested() {
    if (g_recenterAsked.exchange(false)) return true;
    static DWORD lastPoll = 0;
    const DWORD now = time_scale::RealTicks();
    if (now - lastPoll < 250) return false;
    lastPoll = now;
    const std::wstring path = entry::ModDir() + L"\\lhobvr_recenter";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    DeleteFileW(path.c_str());
    return true;
}

}  // namespace

void OnPresent() {
    const auto cfg = live_config::Get();
    const bool want = cfg->GetBool("features.stereo_view") && camera_hook::Installed() && entry::KnownBuild();
    float game[16];
    const bool haveGame = camera_hook::MainCameraWorld(game);

    if (haveGame) g_sceneFrames++, g_noSceneFrames = 0;
    else g_noSceneFrames++, g_sceneFrames = 0;
    if (!g_scene && g_sceneFrames >= 3) g_scene = true;
    if (g_scene && g_noSceneFrames >= 3) g_scene = false;
    static bool s_logged = false, s_was = false;
    if (!s_logged || g_scene != s_was) {
        LOG_I("stereo_view: %s", g_scene ? "scene camera present - 3D from the game camera"
                                         : "no scene camera (menu, logo, loading) - flat screen");
        s_logged = true, s_was = g_scene;
    }
    const bool active = want && g_scene && haveGame;

    xr_bridge::SetWantStereo(active);
    const xr_bridge::EyeTarget eye = xr_bridge::NextEye();
    float axes[9];
    if (eye.valid) table::XrQuatToLhAxes(eye.quat[0], eye.quat[1], eye.quat[2], eye.quat[3], axes);
    const bool stereo = active && eye.valid && eye.stereo && !eye.movie;
    if (stereo && (!g_headRefOk || eye.recenterGeneration != g_headRefGen || RecenterRequested())) {
        const table::Vec3 head = table::XrToLh(eye.headPos[0], eye.headPos[1], eye.headPos[2]);
        g_headRef = table::PlaceTable(head, axes, 0.0f, 0.0f);  // centre = head, heading = head's
        g_headRefOk = true;
        g_headRefGen = eye.recenterGeneration;
        LOG_I("stereo_view: recentred - head at (%.2f %.2f %.2f) m, heading %.0f deg = the game camera", head.x, head.y,
              head.z, g_headRef.yaw * 57.29578f);
    }

    AcquireSRWLockExclusive(&g_lock);
    g_active = stereo;
    g_viewOk = g_lensOk = false;
    if (stereo) {
        // vr.debug_same_eyes: both eyes from the head centre (no depth) - test only
        const float* ep = cfg->GetBool("vr.debug_same_eyes") ? eye.headPos : eye.pos;
        const table::Vec3 p = table::XrToLh(ep[0], ep[1], ep[2]);
        float scale = static_cast<float>(cfg->GetFloat("play.world_scale"));
        if (!(scale >= 0.1f && scale <= 5.0f)) scale = 1.0f;
        table::EyeCamera(g_view, {game[12], game[13], game[14]}, table::YawOf(game), scale, g_headRef, p, axes);
        g_viewOk = true;
        for (float v : g_view)
            if (!std::isfinite(v)) g_viewOk = false;
        g_lensOk = cfg->GetBool("vr.headset_lens") &&
                   table::LensFromFov(eye.fov[0], eye.fov[1], eye.fov[2], eye.fov[3], g_fov, g_hw);
        g_active = g_viewOk;
    }
    g_frameEye.store(g_active ? eye.eye : -1);
    ReleaseSRWLockExclusive(&g_lock);
    if (eye.valid) {
        xr_bridge::SetEyeFade(eye.eye, false, nullptr, 0, 0, 0, 0, 0);  // the view-edge fade comes in a later stage
        if (!eye.stereo) xr_bridge::SetEyeFade(1 - eye.eye, false, nullptr, 0, 0, 0, 0, 0);
    }
    static DWORD s_lastLog = 0;
    if (g_active && time_scale::RealTicks() - s_lastLog > 10000) {
        s_lastLog = time_scale::RealTicks();
        LOG_I("stereo_view: eye %d at (%.2f %.2f %.2f), game camera (%.2f %.2f %.2f), lens fov %.3f h/w %.3f%s", eye.eye,
              g_view[12], g_view[13], g_view[14], game[12], game[13], game[14], g_fov, g_hw, g_lensOk ? "" : " (not used)");
    }
}

bool Active() {
    AcquireSRWLockShared(&g_lock);
    const bool a = g_active;
    ReleaseSRWLockShared(&g_lock);
    return a;
}

int FrameEye() { return g_frameEye.load(); }

bool EyeCamera(float out[16]) {
    AcquireSRWLockShared(&g_lock);
    const bool ok = g_active && g_viewOk;
    if (ok) memcpy(out, g_view, sizeof(g_view));
    ReleaseSRWLockShared(&g_lock);
    return ok;
}

bool Lens(float& fovV, float& hOverW) {
    AcquireSRWLockShared(&g_lock);
    const bool ok = g_active && g_lensOk;
    fovV = g_fov, hOverW = g_hw;
    ReleaseSRWLockShared(&g_lock);
    return ok;
}

void RequestRecenter() {
    g_recenterAsked = true;
    LOG_I("stereo_view: recenter requested");
}

}  // namespace lhobvr::stereo_view
