#include "render/tabletop.h"
#include "render/second_eye.h"

#include <windows.h>

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "core/config.h"
#include "core/time_scale.h"
#include "core/entry.h"
#include "core/table_math.h"
#include "core/camp_scene.h"
#include "core/map_travel.h"
#include "core/view_align.h"
#include "diagnostics/log.h"
#include "render/camera_hook.h"
#include "input/xinput_hook.h"
#include "render/view_math.h"
#include "vr/xr_bridge.h"

namespace lhobvr::tabletop {
namespace {

// Game build 660: world matrix of the character the player controls (follows
// character switching), in the exe's data section. Found with the mem_scan
// tool by walking the character around; see TARGET_PROFILE.
constexpr float kSnapUnits = 8.0f;  // farther than this = teleport/level change: jump, don't glide

SRWLOCK g_lock = SRWLOCK_INIT;
bool g_active = false;
// cutscene.screen_3d: cutscenes drawn once per eye from the game's own camera moved
// sideways, shown on the flat screen (the host cuts the edges so that things at the
// convergence distance sit at the screen).
bool g_movie = false, g_movieSecond = false;
float g_movieSide = 0.0f;         // this eye's sideways move, game units (+ = right)
float g_movieBase[16];            // the game camera both eyes of a pair start from
bool g_movieBaseOk = false;
unsigned g_movieGen = 0;          // g_viewGen g_movieBase was last looked at for
float g_view[16];  // camera world matrix to use this frame
float g_tableYaw = 0.0f, g_gameYaw = 0.0f, g_turn = 0.0f;
float g_speed = 0.0f;  // how fast the model slides under the viewer (room m/s, smoothed)
bool g_haveYaws = false;

table::Vec3 g_anchor;
bool g_anchorValid = false;
LARGE_INTEGER g_lastTick{};

// Headset: where the table sits in the room, and the lens for the next eye.
table::RoomTable g_room;
table::RoomTable g_headRef;  // play.view = game_camera: the head pose that sits at the game camera
bool g_roomValid = false;
uint32_t g_roomGeneration = 0;
bool g_lensValid = false;
bool g_wide = false;  // play.cinema_wide: this picture shows 16:9, squeezed into a narrower one
std::atomic<bool> g_hudAside{false};  // FrameHudAside()
float g_lensFov = 0.0f, g_lensHw = 0.0f;
// play.outside_view_window / _fade_width, adjustable in VR (hold the adjust
// grip, right stick) with the numbers shown on screen (osd.cpp)
float g_fadeWindow = 2.5f, g_fadeSoft = 1.0f, g_fadeSeenW = -1.0f, g_fadeSeenS = -1.0f;
float g_ss = -1.0f;
float g_testAway = 0.0f;  // lhobvr_adjust "away v" (offline tests)
DWORD g_testAwaySince = 0;  // vr.supersampling as adjusted in VR (applies at the next start)
DWORD g_osdSince = 0;  // when the readout was last asked for
bool g_osdAsked = false;
float g_osdU = 0.5f, g_osdV = 0.4f;
bool g_gameViewNow = false;
std::atomic<bool> g_cinemaPlay{false};  // CinemaPlay()
std::atomic<int> g_frameEye{-1};  // FrameEye()
std::atomic<bool> g_framePair{false};  // FramePairInOne()
std::atomic<unsigned> g_viewGen{0}, g_lastReplaceGen{0};  // BUG-019 diagnostic


view_align::State g_align;
bool g_jumpedSinceAlign = false;
std::atomic<bool> g_recenterAsked{false};

// The player's adjustments (guarded by g_lock). Taken from the settings at
// start and whenever the settings file changes them; changed in VR by Adjust.
struct Adj {
    float heightM = 0.0f, turnDeg = 0.0f, scale = 0.1f;
};
Adj g_adj, g_adjSeen;  // current, and the settings values last taken
bool g_adjInit = false;
Adj g_cutAdj{};          // the view during a cutscene: defaults at each start, never saved
bool g_inCutscene = false;
constexpr float kMinScale = 0.03f, kMaxScale = 0.5f, kMaxHeight = 0.5f;

bool Differs(const Adj& a, const Adj& b) {
    return std::fabs(a.heightM - b.heightM) > 1e-4f || std::fabs(a.turnDeg - b.turnDeg) > 1e-3f ||
           std::fabs(a.scale - b.scale) > 1e-5f;
}

float Clamp(float v, float lo, float hi, bool& hit) {
    if (v < lo) { hit = true; return lo; }
    if (v > hi) { hit = true; return hi; }
    return v;
}

// Recenter: controller combo (RequestRecenter) or the file `lhobvr_recenter`.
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

// Developer test of the VR table controls without a headset: the file
// `lhobvr_adjust` holding "height_m turn_deg scale_factor" (or "reset") applies
// one adjustment and saves it, exactly as releasing the adjust button does.
void PollAdjustFile();

bool ReadPlayer(table::Vec3& out) {  // The Hobbit: camera_hook::CharacterPos (exe+0x10C2310)
    float p[3];
    if (!camera_hook::CharacterPos(p)) return false;
    out = {p[0], p[1], p[2]};
    return true;
}

}  // namespace

// BUG-019 diagnostic: how unevenly each eye's camera moves. Smooth head
// motion gives small second differences; a shake gives large ones. Per eye,
// every 10 s: camera position, table anchor and table heading (game units).
struct ShakeStat {
    float pos[3][3] = {}, anc[3][3] = {}, yaw[3] = {}, fwd[3][3] = {}, hfwd[3][3] = {};
    double fwdSum = 0, hfwdSum = 0;
    float fwdMax = 0, hfwdMax = 0;
    int n = 0;
    double camSum = 0, ancSum = 0, yawSum = 0;
    float camMax = 0, ancMax = 0, yawMax = 0;
    int count = 0;
};
ShakeStat g_shake[2];
DWORD g_shakeLog = 0;
float Second(const float a[3][3]) {
    float s = 0;
    for (int k = 0; k < 3; ++k) {
        const float d = a[2][k] - 2 * a[1][k] + a[0][k];
        s += d * d;
    }
    return std::sqrt(s);
}
// play.camera_turn_smoothing (BUG-015): the Hobbit's own camera turns with a
// frame-to-frame wobble (seen with the mod's camera untouched). Flat that is a
// pixel or two; in VR you sit inside the camera and the whole world wobbles.
// An alpha-beta tracker follows the heading: steady turns pass without lag,
// the wobble is ironed out, and a camera cut (big jump) snaps straight through.
struct TurnFilter {
    bool ok = false;
    float yaw = 0.0f, rate = 0.0f;  // radians, radians per second
    int64_t last = 0;
};
TurnFilter g_turnTrack;
float WrapPi(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}
float SmoothTurn(float measured, float strength) {
    int64_t f = 1;
    const int64_t now = time_scale::GameFrameStart(&f);
    const float dt = g_turnTrack.ok && f > 0 ? static_cast<float>(static_cast<double>(now - g_turnTrack.last) / f) : 0.0f;
    g_turnTrack.last = now;
    if (strength <= 0.0f || !g_turnTrack.ok || dt <= 0.0f || dt > 0.1f) {
        g_turnTrack.ok = true, g_turnTrack.yaw = measured, g_turnTrack.rate = 0.0f;
        return measured;
    }
    const float predicted = WrapPi(g_turnTrack.yaw + g_turnTrack.rate * dt);
    const float r = WrapPi(measured - predicted);
    if (std::fabs(r) > 0.35f) {  // camera cut or snap: follow at once
        g_turnTrack.yaw = measured, g_turnTrack.rate = 0.0f;
        return measured;
    }
    const float s = strength > 0.95f ? 0.95f : strength;
    const float alpha = 1.0f - 0.85f * s;              // 1 = raw, 0.19 = strongest
    const float beta = alpha * alpha / (2.0f - alpha);  // critically damped pairing
    g_turnTrack.yaw = WrapPi(predicted + alpha * r);
    g_turnTrack.rate += beta * r / dt;
    return g_turnTrack.yaw;
}

void NoteEyeShake(int e, const float* view, const table::Vec3& anchor, float yaw, const float* quat) {
    if (e < 0 || e > 1) return;
    ShakeStat& st = g_shake[e];
    for (int i = 0; i < 2; ++i) {
        memcpy(st.pos[i], st.pos[i + 1], sizeof(st.pos[i]));
        memcpy(st.anc[i], st.anc[i + 1], sizeof(st.anc[i]));
        st.yaw[i] = st.yaw[i + 1];
        memcpy(st.fwd[i], st.fwd[i + 1], sizeof(st.fwd[i]));
        memcpy(st.hfwd[i], st.hfwd[i + 1], sizeof(st.hfwd[i]));
    }
    // facing: the eye camera's forward axis, and the headset's own (OpenXR forward = q * (0,0,-1))
    st.fwd[2][0] = view[8], st.fwd[2][1] = view[9], st.fwd[2][2] = view[10];
    const float qx = quat[0], qy = quat[1], qz = quat[2], qw = quat[3];
    st.hfwd[2][0] = -2.0f * (qx * qz + qw * qy);
    st.hfwd[2][1] = -2.0f * (qy * qz - qw * qx);
    st.hfwd[2][2] = -(1.0f - 2.0f * (qx * qx + qy * qy));
    st.pos[2][0] = view[12], st.pos[2][1] = view[13], st.pos[2][2] = view[14];
    st.anc[2][0] = anchor.x, st.anc[2][1] = anchor.y, st.anc[2][2] = anchor.z;
    st.yaw[2] = yaw;
    if (++st.n < 3) return;
    const float c = Second(st.pos), a = Second(st.anc), y = std::fabs(st.yaw[2] - 2 * st.yaw[1] + st.yaw[0]);
    st.camSum += c, st.ancSum += a, st.yawSum += y, ++st.count;
    const float f = Second(st.fwd), hf = Second(st.hfwd);
    st.fwdSum += f, st.hfwdSum += hf;
    st.fwdMax = (std::max)(st.fwdMax, f), st.hfwdMax = (std::max)(st.hfwdMax, hf);
    st.camMax = (std::max)(st.camMax, c), st.ancMax = (std::max)(st.ancMax, a), st.yawMax = (std::max)(st.yawMax, y);
    const DWORD t = time_scale::RealTicks();
    if (e == 1 && t - g_shakeLog >= 10000) {
        g_shakeLog = t;
        for (int k = 0; k < 2; ++k) {
            ShakeStat& s2 = g_shake[k];
            if (s2.count)
                LOG_I("tabletop: eye %d camera unevenness avg %.5f max %.5f | table anchor / game camera avg %.5f max %.5f | heading avg %.6f max %.6f (%d frames)",
                      k, s2.camSum / s2.count, s2.camMax, s2.ancSum / s2.count, s2.ancMax, s2.yawSum / s2.count, s2.yawMax,
                      s2.count);
            if (s2.count)
                LOG_I("tabletop: eye %d facing unevenness: eye camera avg %.6f max %.6f | headset avg %.6f max %.6f",
                      k, s2.fwdSum / s2.count, s2.fwdMax, s2.hfwdSum / s2.count, s2.hfwdMax);
            s2.fwdSum = s2.hfwdSum = 0, s2.fwdMax = s2.hfwdMax = 0;
            s2.camSum = s2.ancSum = s2.yawSum = 0, s2.camMax = s2.ancMax = s2.yawMax = 0, s2.count = 0;
        }
    }
}

void OnPresent() {
    PollAdjustFile();
    const auto cfg = live_config::Get();
    const bool want = cfg->GetBool("features.tabletop") && camera_hook::Installed() && entry::KnownBuild();
    float game[16];
    const bool haveGame = camera_hook::MainCameraWorld(game);

    LARGE_INTEGER now, freq;
    now.QuadPart = time_scale::RealQpc();  // real time: the table never speeds up with fast-forward
    QueryPerformanceFrequency(&freq);
    float dt = g_lastTick.QuadPart ? static_cast<float>(now.QuadPart - g_lastTick.QuadPart) / freq.QuadPart : 0.0f;
    g_lastTick = now;
    if (dt < 0.0f || dt > 0.25f) dt = 0.25f;

    // settings -> adjustments (at start, and when the file changed them)
    const Adj fromCfg{static_cast<float>(cfg->GetFloat("table.height_offset_m")),
                      static_cast<float>(cfg->GetFloat("table.turn_deg")),
                      static_cast<float>(cfg->GetFloat("table.world_scale"))};
    AcquireSRWLockExclusive(&g_lock);
    if (!g_adjInit || Differs(fromCfg, g_adjSeen)) {
        g_adj = fromCfg;
        g_adjSeen = fromCfg;
        g_adjInit = true;
    }
    {
        const float w = static_cast<float>(cfg->GetFloat("play.outside_view_window"));
        const float sft = static_cast<float>(cfg->GetFloat("play.outside_view_fade_width"));
        if (w != g_fadeSeenW || sft != g_fadeSeenS) g_fadeWindow = g_fadeSeenW = w, g_fadeSoft = g_fadeSeenS = sft;
    }
    // table.cutscene_default_view: every cutscene starts from the default
    // height/turn/scale; the player's own view (g_adj) is kept apart and comes
    // back when the cutscene ends
    const bool cutscene = want && cfg->GetBool("table.cutscene_default_view") && camera_hook::InCutscene();
    if (cutscene != g_inCutscene) {
        g_inCutscene = cutscene;
        if (cutscene) g_cutAdj = Adj{};
        LOG_I("tabletop: %s (%u views, %u cameras)",
              cutscene ? "cutscene - default view (your own view is kept)" : "cutscene over - back to your own view",
              camera_hook::StableCalls(), camera_hook::StableCameras());
    }
    const Adj adj = g_inCutscene ? g_cutAdj : g_adj;
    ReleaseSRWLockExclusive(&g_lock);
    const float turn = adj.turnDeg * 0.01745329f;

    table::Vec3 player;
    const bool havePlayer = want && ReadPlayer(player);
    // with the table off, still log arrivals in a new area (test scripts wait for it)
    if (!want && entry::KnownBuild() && ReadPlayer(player)) {
        static table::Vec3 shadow{};
        static bool shadowValid = false;
        if (table::Follow(shadow, shadowValid, player, dt, 1.0f, 1.0f, kSnapUnits))
            LOG_I("tabletop: (table off) player placed at (%.2f %.2f %.2f)", shadow.x, shadow.y, shadow.z);
    }
    const table::Vec3 anchorBefore = g_anchor;
    const bool anchorWasValid = g_anchorValid;
    if (havePlayer) {
        const float scale = adj.scale;
        const float deadzone = static_cast<float>(cfg->GetFloat("table.follow_deadzone_m")) / scale;
        const bool jumped = table::Follow(g_anchor, g_anchorValid, player, dt,
                                          static_cast<float>(cfg->GetFloat("table.follow_speed")), deadzone, kSnapUnits);
        if (jumped && haveGame) {
            g_tableYaw = table::YawOf(game);
            LOG_I("tabletop: table placed at (%.2f %.2f %.2f), heading %.0f deg, game camera %.2f units from the player (%.2f up)",
                  g_anchor.x, g_anchor.y, g_anchor.z, g_tableYaw * 57.29578f,
                  table::Len(table::Sub({game[12], game[13], game[14]}, player)), game[13] - player.y);
        }
        g_jumpedSinceAlign |= jumped;
    }
    if (want && haveGame && g_anchorValid) {
        // table.align_to_game_camera: snap the heading to the game camera's once it
        // settles after a new area / cutscene start or end / cutscene camera cut
        const bool gameHasControl = camera_hook::NonInteractive() || camera_hook::MapOpen();
        if (g_align.init && gameHasControl != g_align.nonInteractive)
            LOG_I("tabletop: %s (cameras/frame %u)", gameHasControl ? "the game has control (cutscene/menu)" : "the player has control",
                  camera_hook::StableCameras());
        const view_align::Reason r =
            view_align::Update(g_align, table::YawOf(game), {game[12], game[13], game[14]}, gameHasControl,
                               g_jumpedSinceAlign, g_tableYaw, dt);
        g_jumpedSinceAlign = false;
        if (r != view_align::Reason::None && cfg->GetBool("table.align_to_game_camera")) {
            const float before = g_tableYaw;
            g_tableYaw = table::YawOf(game);
            LOG_I("tabletop: view turned to the game camera (%s): heading %.0f -> %.0f deg", view_align::ReasonText(r),
                  before * 57.29578f, g_tableYaw * 57.29578f);
        }
    }

    // table.cutscene_screen: story cutscenes play on the flat 16:9 screen with
    // the game's own camera (like the menus); the table comes back after
    // table.event_screen: also in-level scripted events and the pause menu (the
    // game holds control: camera pattern below gameplay's). Brief dips (doors,
    // area loads, ~0.5 s, 10 cameras) don't count: control must stay with the
    // game 0.8 s, or Start was just pressed (pause opens at once), or the game
    // draws 7 cameras or fewer (cutscene/event/menu: at once).
    static float s_heldS = 0.0f;
    static DWORD s_startTick = 0;
    static bool s_startWas = false;
    const bool startNow = (xinput_hook::Buttons() & 0x0010) != 0;  // XINPUT_GAMEPAD_START
    if (startNow && !s_startWas) s_startTick = time_scale::RealTicks();
    s_startWas = startNow;
    // Fast path (user 2026-12-16: "switch in and out of cinema screen mode faster"):
    // cutscenes, events and menus draw 7 cameras or fewer, while the brief dips
    // (doors, area changes) draw 10 - so 3 frames in a row at <= 7 is enough.
    static int s_fewCams = 0;
    const unsigned camsNow = camera_hook::CamerasLastFrame();
    s_fewCams = (want && camsNow != 0 && camsNow <= 7) ? s_fewCams + 1 : 0;
    const bool fewCams = s_fewCams >= 3;
    const bool gameHolds = want && (camera_hook::NonInteractive() || fewCams);
    s_heldS = gameHolds ? s_heldS + dt : 0.0f;
    const bool startRecent = time_scale::RealTicks() - s_startTick < 1500;
    const bool event = cfg->GetBool("table.event_screen") && gameHolds && (fewCams || s_heldS >= 0.8f || startRecent);
    const bool story = camera_hook::InCutscene();
    const bool cauldron = camera_hook::InCauldron();
    // table.gameplay_screen (BUG-015 test): gameplay on the flat screen too, one
    // picture per headset frame like the (smooth) cutscenes, instead of 3D pairs
    // play.cinema: the same as a way to play, if wanted in 3D like a 3D movie
    const bool cinema = cfg->GetBool("play.cinema");
    const bool flatPlay = cinema || cfg->GetBool("table.gameplay_screen");
    // table.map_screen (BUG-021): the map is drawn for a 16:9 picture; in 3D the
    // headset's wide view showed the desk and the map beyond its frame
    // table.map_travel_screen (BUG-022): and it stays there while the game flies
    // the character to the chosen place, or until the new area loads
    static map_travel::State s_travel;
    // table.camp_screen (BUG-026): the time-of-day scene at a campsite
    static camp_scene::State s_camp;
    bool camp = false;
    {
        const bool was = s_travel.on;
        table::Vec3 p;
        const bool have = want && ReadPlayer(p);
        const float pos[3] = {p.x, p.y, p.z};
        const bool campWas = s_camp.on;
        camp = camp_scene::Update(s_camp, have ? pos : nullptr, dt);
        if (camp != campWas) LOG_I("tabletop: time-of-day scene %s", camp ? "starts" : "over");
        camp = camp && cfg->GetBool("table.camp_screen");
        const map_travel::End end =
            map_travel::Update(s_travel, want && camera_hook::MapOpen(), static_cast<int>(camera_hook::StableCameras()),
                               gameHolds || !want, have ? pos : nullptr, dt);
        if (s_travel.on && !was)
            LOG_I("tabletop: map closed (%d cameras, %d in play) - waiting to see if this is a journey", s_travel.mapCams, s_travel.playCams);
        if (end != map_travel::End::None)
            LOG_I("tabletop: map journey over after %.1f s: %s (%s, %u cameras, %.1f units/s)", s_travel.t, map_travel::EndText(end),
                  s_travel.flying ? "flew" : "did not fly", camera_hook::StableCameras(), s_travel.speed);
    }
    const bool travel = s_travel.on && cfg->GetBool("table.map_travel_screen");
    const bool map = cfg->GetBool("table.map_screen") && (camera_hook::MapOpen() || travel);
    const bool screen = want && (flatPlay || map || camp || (cfg->GetBool("table.cutscene_screen") && (story || event)));
    static bool s_screen = false;
    if (screen != s_screen) {
        s_screen = screen;
        LOG_I("tabletop: %s", screen ? (map ? "map - shown on the flat 16:9 screen" : camp ? "time of day - shown on the flat 16:9 screen" : story ? "cutscene - shown on the flat 16:9 screen"
                                              : (startRecent ? "pause menu - shown on the flat 16:9 screen"
                                                             : "game event (no control) - shown on the flat 16:9 screen"))
                                     : "cutscene over - back to play");
    }
    const bool active = want && g_anchorValid && !screen;
    // 3D movie: cutscenes and the intros, not the pause menu, menus or loading
    const bool intro = camera_hook::InIntro();
    const bool cutsceneMovie = screen && cfg->GetBool("cutscene.screen_3d") && ((story && !cauldron) || intro || camera_hook::InLevelCutscene());
    // play.cinema: playing, so not a menu, the map, loading or a cutscene
    static int s_playing = 0;
    table::Vec3 hero;
    const bool heroOk = want && haveGame && ReadPlayer(hero);
    if (!cinema || !heroOk || fewCams || story || intro || map || camp) s_playing = 0;
    else if (camsNow > 7) s_playing = 30;
    else if (s_playing > 0) --s_playing;
    const bool cinemaPlay = screen && s_playing > 0;
    if (cinemaPlay != g_cinemaPlay.load()) LOG_I("tabletop: cinema mode: %s", cinemaPlay ? "playing on the screen" : "not playing (menu, map, cutscene, loading or off)");
    g_cinemaPlay.store(cinemaPlay);
    xr_bridge::SetCinemaPlay(cinemaPlay);
    const bool playMovie = cinemaPlay && cfg->GetBool("play.cinema_3d");
    const bool movie = cutsceneMovie || playMovie;
    // what sits at the screen: a little in front of the player's character
    static float s_heroAway = 0.0f;
    if (cinemaPlay) {
        float away = (hero.x - game[12]) * game[8] + (hero.y - game[13]) * game[9] + (hero.z - game[14]) * game[10];
        away = 0.9f * std::fmin(40.0f, std::fmax(0.8f, away));
        s_heroAway = s_heroAway <= 0.0f ? away : s_heroAway + (away - s_heroAway) * (1.0f - std::exp(-dt / 0.5f));
        static float s_logged = 0.0f;
        if (std::fabs(s_heroAway - s_logged) > 0.5f * s_logged) s_logged = s_heroAway, LOG_I("tabletop: cinema 3D: things %.2f units away sit at the screen", s_logged);
    } else {
        s_heroAway = 0.0f;
    }
    const float movieCrop = 0.017f * static_cast<float>(cfg->GetFloat("cutscene.screen_3d_strength"));
    static bool s_movie = false;
    if (movie != s_movie) {
        s_movie = movie;
        LOG_I("tabletop: 3D movie screen %s", playMovie ? "on (play.cinema_3d)" : movie ? "on (cutscene.screen_3d)" : "off");
    }
    {
        // table slide speed in the room (a jump/teleport is a cut, not a slide)
        float v = 0.0f;
        if (anchorWasValid && g_anchorValid && dt > 0.0f) {
            const float d = table::Len(table::Sub(g_anchor, anchorBefore));
            if (d < kSnapUnits) v = d * adj.scale / dt;
        }
        const float k = 1.0f - std::exp(-dt / 0.15f);
        g_speed += (v - g_speed) * k;
        static float maxSpeed = 0.0f;
        static unsigned n = 0;
        if (g_speed > maxSpeed) maxSpeed = g_speed;
        if (++n % 600 == 0) {
            if (maxSpeed > 0.001f) LOG_D("tabletop: fastest table slide in the last 600 frames %.3f m/s", maxSpeed);
            maxSpeed = 0.0f;
        }
    }
    xr_bridge::SetWantStereo(active || movie);
    xr_bridge::SetWantMovie(movie ? movieCrop : 0.0f);
    const xr_bridge::EyeTarget eye = xr_bridge::NextEye();
    const float scale = adj.scale;
    const float d = static_cast<float>(cfg->GetFloat("table.preview_distance_m"));
    const float h = static_cast<float>(cfg->GetFloat("table.preview_height_m"));
    float axes[9];
    if (eye.valid) table::XrQuatToLhAxes(eye.quat[0], eye.quat[1], eye.quat[2], eye.quat[3], axes);
    if (eye.valid && eye.stereo && !eye.movie && (!g_roomValid || eye.recenterGeneration != g_roomGeneration || RecenterRequested())) {
        const table::Vec3 head = table::XrToLh(eye.headPos[0], eye.headPos[1], eye.headPos[2]);
        g_room = table::PlaceTable(head, axes, d, h);
        g_headRef.center = head;
        g_headRef.yaw = g_room.yaw;
        g_roomValid = true;
        g_roomGeneration = eye.recenterGeneration;
        LOG_I("tabletop: table placed in the room at (%.2f %.2f %.2f) m, heading %.0f deg (head at %.2f %.2f %.2f)",
              g_room.center.x, g_room.center.y, g_room.center.z, g_room.yaw * 57.29578f, head.x, head.y, head.z);
    }

    const bool gameView = cfg->GetString("play.view") == "game_camera";
    g_gameViewNow = gameView && active;
    AcquireSRWLockExclusive(&g_lock);
    g_active = active;
    g_lensValid = false;
    g_movie = movie && eye.valid && eye.stereo && eye.movie;
    if (g_movie) {
        // Far things end up `movieCrop` of the picture's width apart, things at the
        // convergence distance not at all, whatever the shot's zoom.
        float fov = 0.0f, hw = 0.0f;
        float tanH = 0.6f;
        if (camera_hook::UsedLens(fov, hw) && fov > 0.05f && hw > 0.05f) tanH = std::tan(0.5f * fov) / hw;
        const float apart = 2.0f * tanH * (playMovie ? s_heroAway : static_cast<float>(cfg->GetFloat(intro ? "cutscene.screen_3d_intro_distance" : "cutscene.screen_3d_distance"))) * movieCrop;
        g_movieSide = (eye.eye == 0 ? -0.5f : 0.5f) * apart;
        g_movieSecond = eye.second;
        if (eye.pairInOne) second_eye::SetOtherEye(-2.0f * g_movieSide, 1.0f / tanH);
    } else {
        g_movieBaseOk = false;
    }
    bool fadeSet = false;
    const bool cinemaEye = g_movie && playMovie;  // its HUD goes on the panel too, which then lies on the screen
    const bool flatCinema = cinemaPlay && !movie && eye.valid && !eye.stereo;
    if (!eye.second) {  // both eyes of a pair alike
        constexpr float kWide = 0.5625f;
        float fov = 0.0f, hw = 0.0f;
        const bool wide = (cinemaEye || flatCinema) && cfg->GetBool("play.cinema_wide") && camera_hook::GameLens(fov, hw) && hw > kWide * 1.02f && hw < 0.9f;
        if (wide != g_wide) LOG_I("tabletop: cinema mode: %s", wide ? "16:9 view squeezed into the game's narrower picture" : "picture in its own shape");
        g_wide = wide;
        xr_bridge::SetFrameShape(wide ? kWide : 0.0f);
    }
    g_hudAside.store(flatCinema && g_wide);
    g_frameEye.store(g_hudAside.load() ? 0 : (g_active || cinemaEye) && eye.valid && eye.stereo ? eye.eye : -1);
    g_viewGen.fetch_add(1);
    g_framePair.store((g_active || cinemaEye) && eye.valid && eye.stereo && eye.pairInOne);
    if (g_framePair.load() && !cinemaEye) {  // where the other eye is, in the drawn eye's own axes and the game's measure
        const table::Vec3 other = table::XrToLh(eye.otherPos[0], eye.otherPos[1], eye.otherPos[2]);
        const table::Vec3 apart = table::Sub(other, table::XrToLh(eye.pos[0], eye.pos[1], eye.pos[2]));
        const float worldScale = gameView ? static_cast<float>(cfg->GetFloat("play.world_scale")) : scale;
        second_eye::SetOtherEye((apart.x * axes[0] + apart.y * axes[1] + apart.z * axes[2]) / worldScale, 1.0f / std::tan(eye.fov[1]));
    }
    if (g_active && eye.valid && eye.stereo) {
        // vr.debug_same_eyes: both eyes from the head centre (no 3D) - diagnostic only
        const float* ep = live_config::Get()->GetBool("vr.debug_same_eyes") ? eye.headPos : eye.pos;
        const table::Vec3 p = table::XrToLh(ep[0], ep[1], ep[2]);
        // vr.pair_same_moment (BUG-014): the game draws the right eye one game
        // frame (~7 ms) after the left. Both eyes of a pair start from the
        // camera / table position of the pair's first eye, so a moving camera
        // or sliding table adds no false depth (except across a camera cut).
        const bool sameMoment = cfg->GetBool("vr.pair_same_moment");
        static float s_pairGame[16];
        static bool s_pairGameOk = false;
        static table::Vec3 s_pairAnchor;
        static float s_pairYaw = 0.0f;
        static bool s_pairAnchorOk = false;
        if (gameView && haveGame) {
            const float* cam = game;
            static float s_pairTurn = 0.0f;
            float camTurn = SmoothTurn(table::YawOf(game), static_cast<float>(cfg->GetFloat("play.camera_turn_smoothing")));
            if (sameMoment) {
                const float dx = s_pairGame[12] - game[12], dy = s_pairGame[13] - game[13], dz = s_pairGame[14] - game[14];
                const float fwd = s_pairGame[8] * game[8] + s_pairGame[9] * game[9] + s_pairGame[10] * game[10];
                const bool same = s_pairGameOk && dx * dx + dy * dy + dz * dz < 0.25f && fwd > 0.995f;
                if (!eye.second || !same) memcpy(s_pairGame, game, sizeof(s_pairGame)), s_pairTurn = camTurn;
                s_pairGameOk = true;
                cam = s_pairGame;
                camTurn = s_pairTurn;
            }
            // play.view = game_camera: your head sits where the game camera is,
            // facing its heading; the horizon stays level (head pitch only)
            table::EyeCamera(g_view, {cam[12], cam[13], cam[14]}, camTurn,
                             static_cast<float>(cfg->GetFloat("play.world_scale")), g_headRef, p, axes);
            NoteEyeShake(eye.eye, g_view, {cam[12], cam[13], cam[14]}, camTurn, eye.quat);
            if (!std::isfinite(g_view[12])) {
                static unsigned n = 0;
                if (n++ < 5)
                    LOG_W("tabletop: eye camera not finite: game (%.2f %.2f %.2f) yaw %.3f scale %.3f head ref (%.2f %.2f %.2f) yaw %.3f eye (%.3f %.3f %.3f)",
                          game[12], game[13], game[14], table::YawOf(game), cfg->GetFloat("play.world_scale"), g_headRef.center.x,
                          g_headRef.center.y, g_headRef.center.z, g_headRef.yaw, p.x, p.y, p.z);
            }
            // play.outside_view_fade: the host darkens what the game camera
            // doesn't show (walls/rooms the game never built for its view)
            // play.return_to_area: head moved too far from where you recentred
            // -> the host fades to black and shows "Return To Play Area"
            float away = 0.0f;
            if (cfg->GetBool("play.return_to_area")) {
                const table::Vec3 hp = table::XrToLh(eye.headPos[0], eye.headPos[1], eye.headPos[2]);
                const float dx = hp.x - g_headRef.center.x, dz = hp.z - g_headRef.center.z, dy = hp.y - g_headRef.center.y;
                const float r = static_cast<float>(cfg->GetFloat("play.area_radius_m"));
                const float hgt = static_cast<float>(cfg->GetFloat("play.area_height_m"));
                const float beyond = std::max(std::sqrt(dx * dx + dz * dz) - r, std::fabs(dy) - hgt);
                away = std::min(1.0f, std::max(0.0f, beyond / 0.05f));  // fully black 5 cm past the edge
                static bool wasAway = false;
                if ((away >= 1.0f) != wasAway) {
                    wasAway = away >= 1.0f;
                    LOG_I("tabletop: head %s the play area (%.2f m sideways, %.2f m up/down from where you recentred)",
                          wasAway ? "left" : "back in", std::sqrt(dx * dx + dz * dz), dy);
                }
            }
            if (g_testAway > 0.0f) {
                if (time_scale::RealTicks() - g_testAwaySince < 5000) away = std::max(away, g_testAway);
                else g_testAway = 0.0f;
            }
            float gfov = 0.0f, ghw = 0.0f;
            const bool windowFade = cfg->GetBool("play.outside_view_fade");
            if ((windowFade || away > 0.0f) && camera_hook::GameLens(gfov, ghw) && ghw > 0.05f) {
                float q[4];
                table::RelativeQuat(g_view, game, q);
                const float gty = std::tan(0.5f * gfov);
                {   // where the game camera's centre is in this eye's picture (the readout goes there)
                    const float qi[4] = {-q[0], -q[1], -q[2], q[3]};
                    const table::Vec3 c = table::RotateByQuat(qi, {0.0f, 0.0f, 1.0f});
                    if (c.z > 0.1f) {
                        g_osdU = 0.5f + 0.5f * (c.x / c.z) / std::tan(eye.fov[1]);
                        g_osdV = 0.5f - 0.5f * (c.y / c.z) / std::tan(eye.fov[2]);
                    }
                }
                // play.outside_view_level (BUG-025): the game camera looks down, so
                // the fade's top and bottom edges slanted as the head turned
                const bool level = cfg->GetBool("play.outside_view_level");
                if (level) {
                    float lev[16];
                    table::LevelCamera(game, lev);
                    table::RelativeQuat(g_view, lev, q);
                }
                for (int e = 0; e < 2; ++e)
                    if (e == eye.eye || eye.pairInOne)
                        xr_bridge::SetEyeFade(e, true, q, gty / ghw, gty,
                                              g_fadeSoft,
                                              std::tan(eye.fov[1]), std::tan(eye.fov[2]),
                                              windowFade ? g_fadeWindow : 0.0f, away, level, table::PitchOf(game));
                fadeSet = true;
                static DWORD lastLog = 0;
                if (time_scale::RealTicks() - lastLog > 10000) {
                    lastLog = time_scale::RealTicks();
                    LOG_I("tabletop: outside-view fade eye %d: game tan %.3f %.3f, eye tan %.3f %.3f, turn q %.4f %.4f %.4f %.4f",
                          eye.eye, gty / ghw, gty, std::tan(eye.fov[1]), std::tan(eye.fov[2]), q[0], q[1], q[2], q[3]);
                }
            }
        } else {
            table::RoomTable room = g_room;
            room.center.y += adj.heightM;
            table::Vec3 anc = g_anchor;
            float yaw = g_tableYaw;
            if (sameMoment) {
                const table::Vec3 moved = table::Sub(s_pairAnchor, g_anchor);
                if (!eye.second || !s_pairAnchorOk || table::Len(moved) > 0.5f) s_pairAnchor = g_anchor, s_pairYaw = g_tableYaw;
                s_pairAnchorOk = true;
                anc = s_pairAnchor, yaw = s_pairYaw;
            }
            table::EyeCamera(g_view, anc, yaw + turn, scale, room, p, axes);
            NoteEyeShake(eye.eye, g_view, anc, yaw + turn, eye.quat);
        }
        g_lensValid = table::LensFromFov(eye.fov[0], eye.fov[1], eye.fov[2], eye.fov[3], g_lensFov, g_lensHw);
    } else if (g_active && gameView && haveGame) {
        memcpy(g_view, game, sizeof(g_view));  // flat preview: the game's own view
    } else if (g_active) {
        const float hh = h - adj.heightM;  // raising the table = viewer closer above it
        table::TableCamera(g_view, g_anchor, g_tableYaw + turn, scale, {0.0f, hh, -d}, 0.0f, std::atan2(hh, d));
    }
    // play.view = game_camera: you face the game camera's heading, so the stick
    // needs no turning (turning it by the table's heading + your table turn made
    // Harry walk off at an angle - PLAYTEST-4j "drift")
    if (!fadeSet && eye.valid) {
        xr_bridge::SetEyeFade(eye.eye, false, nullptr, 0, 0, 0, 0, 0);
        if (!eye.stereo || eye.pairInOne) xr_bridge::SetEyeFade(1 - eye.eye, false, nullptr, 0, 0, 0, 0, 0);  // flat: both eyes share the picture
    }
    g_haveYaws = g_active && haveGame && !gameView;
    g_turn = turn;
    if (haveGame) g_gameYaw = table::YawOf(game);
    ReleaseSRWLockExclusive(&g_lock);
}

int FrameEye() { return g_frameEye.load(); }
bool CinemaPlay() { return g_cinemaPlay.load(); }
bool FrameHudAside() { return g_hudAside.load(); }
bool FramePairInOne() { return g_framePair.load(); }
bool MovieActive() {
    AcquireSRWLockShared(&g_lock);
    const bool m = g_movie;
    ReleaseSRWLockShared(&g_lock);
    return m;
}
unsigned ViewGeneration() { return g_viewGen.load(); }
unsigned LastReplaceGeneration() { return g_lastReplaceGen.load(); }

bool Active() {
    AcquireSRWLockShared(&g_lock);
    const bool a = g_active || g_movie;
    ReleaseSRWLockShared(&g_lock);
    return a;
}

// This pass's camera for the view that stands in for the main camera.
void PassCamera(float* out, const float* gameCam, const float* frameMain, const float* view) {
    // BUG-027: what still water mirrors is drawn from the scene camera turned over in
    // the surface. Keeping that one's offset from the main camera (below) made it
    // swing against the head, and the picture in the water with it: it gets the eye
    // camera of the scene turned over instead. The game sets it up right after the
    // scene camera it belongs to, which differs a little from the frame's first
    // one while the view moves.
    static float s_scene[16], s_sceneView[16];
    static bool s_haveScene = false;
    float level = 0.0f;
    if (s_haveScene && live_config::Get()->GetBool("render.water_mirror_camera") && IsWaterMirror(gameCam, s_scene, level)) {
        WaterMirrorOf(out, gameCam, s_scene, s_sceneView, level);
        return;
    }
    if (memcmp(gameCam, frameMain, 16 * sizeof(float)) == 0) {
        memcpy(out, view, 16 * sizeof(float));
    } else {
        // keep this pass's offset from the main camera: out = cam * inverse(main) * view
        float inv[16], rel[16], levelCam[16], levelMain[16];
        // BUG-029: ...except its tilt, which would tip the whole world in the headset
        const bool tilted = live_config::Get()->GetBool("play.ignore_camera_tilt") && OnlyTilted(gameCam, frameMain, levelCam, levelMain);
        InvertRigid(inv, tilted ? levelMain : frameMain);
        MatMul(rel, tilted ? levelCam : gameCam, inv);
        MatMul(out, rel, view);
    }
    memcpy(s_scene, gameCam, sizeof(s_scene));
    memcpy(s_sceneView, out, sizeof(s_sceneView));
    s_haveScene = true;
}

void Replace(const float* gameCam, const float* frameMain, float* out) {
    if (live_config::Get()->GetBool("table.debug_game_view")) {  // BUG-010 test
        memcpy(out, gameCam, 16 * sizeof(float));
        return;
    }
    if (MovieActive()) {
        AcquireSRWLockExclusive(&g_lock);
        const unsigned gen = g_viewGen.load();
        g_lastReplaceGen.store(gen);
        if (gen != g_movieGen || !g_movieBaseOk) {
            g_movieGen = gen;
            // The second eye starts from the same camera as the first (a moving camera
            // would otherwise add false depth), except across a cut.
            const float dx = g_movieBase[12] - frameMain[12], dy = g_movieBase[13] - frameMain[13], dz = g_movieBase[14] - frameMain[14];
            const float fwd = g_movieBase[8] * frameMain[8] + g_movieBase[9] * frameMain[9] + g_movieBase[10] * frameMain[10];
            const bool same = g_movieBaseOk && dx * dx + dy * dy + dz * dz < 0.25f && fwd > 0.995f;
            if (!g_movieSecond || !same) memcpy(g_movieBase, frameMain, sizeof(g_movieBase));
            g_movieBaseOk = true;
        }
        float view[16];
        memcpy(view, g_movieBase, sizeof(view));
        for (int i = 0; i < 3; ++i) view[12 + i] += view[i] * g_movieSide;
        ReleaseSRWLockExclusive(&g_lock);
        PassCamera(out, gameCam, frameMain, view);
        return;
    }
    AcquireSRWLockShared(&g_lock);
    g_lastReplaceGen.store(g_viewGen.load());
    PassCamera(out, gameCam, frameMain, g_view);
    ReleaseSRWLockShared(&g_lock);
}

void RequestRecenter() {
    g_recenterAsked = true;
    LOG_I("tabletop: recenter requested");
}

bool Lens(float& fovV, float& hOverW) {
    AcquireSRWLockShared(&g_lock);
    const bool ok = (g_active && g_lensValid) || g_wide;
    fovV = g_wide ? 0.0f : g_lensFov;  // 0: each camera keeps its own angle
    hOverW = g_wide ? 0.5625f : g_lensHw;
    ReleaseSRWLockShared(&g_lock);
    return ok;
}

bool Headings(float& tableYaw, float& gameYaw) {
    AcquireSRWLockShared(&g_lock);
    const bool ok = g_haveYaws;
    tableYaw = g_tableYaw + g_turn;  // the player's turn counts: "forward" stays away from them
    gameYaw = g_gameYaw;
    ReleaseSRWLockShared(&g_lock);
    return ok;
}

bool Adjust(float heightDeltaM, float turnDeltaDeg, float scaleFactor) {
    const float limit = static_cast<float>(live_config::Get()->GetFloat("table.turn_limit_deg"));
    bool hit = false;
    AcquireSRWLockExclusive(&g_lock);
    Adj& a = g_inCutscene ? g_cutAdj : g_adj;  // in a cutscene: only that cutscene's view
    if (heightDeltaM != 0.0f) a.heightM = Clamp(a.heightM + heightDeltaM, -kMaxHeight, kMaxHeight, hit);
    if (turnDeltaDeg != 0.0f) a.turnDeg = Clamp(a.turnDeg + turnDeltaDeg, -limit, limit, hit);
    if (scaleFactor != 1.0f) a.scale = Clamp(a.scale * scaleFactor, kMinScale, kMaxScale, hit);
    ReleaseSRWLockExclusive(&g_lock);
    return hit;
}

void LastView(float out[16]) {
    AcquireSRWLockShared(&g_lock);
    memcpy(out, g_view, sizeof(g_view));
    ReleaseSRWLockShared(&g_lock);
}

bool GameViewActive() {
    AcquireSRWLockShared(&g_lock);
    const bool v = g_gameViewNow;
    ReleaseSRWLockShared(&g_lock);
    return v;
}

bool AdjustFade(float windowFactor, float softDelta) {
    bool hit = false;
    AcquireSRWLockExclusive(&g_lock);
    g_fadeWindow = Clamp(g_fadeWindow * windowFactor, 1.0f, 5.0f, hit);
    g_fadeSoft = Clamp(g_fadeSoft + softDelta, 0.02f, 1.0f, hit);
    g_osdSince = time_scale::RealTicks();
    g_osdAsked = true;
    ReleaseSRWLockExclusive(&g_lock);
    return hit;
}

void ShowFadeValues() {
    AcquireSRWLockExclusive(&g_lock);
    g_osdSince = time_scale::RealTicks();
    g_osdAsked = true;
    ReleaseSRWLockExclusive(&g_lock);
}

void ResetFade() {
    AcquireSRWLockExclusive(&g_lock);
    g_fadeWindow = 2.5f;
    g_fadeSoft = 1.0f;
    g_osdSince = time_scale::RealTicks();
    g_osdAsked = true;
    ReleaseSRWLockExclusive(&g_lock);
    LOG_I("tabletop: view window and edge reset to defaults");
}

void SaveFade() {
    char w[32], sft[32];
    AcquireSRWLockExclusive(&g_lock);
    if (g_fadeSeenW < 0.0f) {  // not read from lhobvr.ini yet (no headset frame so far): keep what it says
        const auto cfg = live_config::Get();
        g_fadeWindow = g_fadeSeenW = static_cast<float>(cfg->GetFloat("play.outside_view_window"));
        g_fadeSoft = g_fadeSeenS = static_cast<float>(cfg->GetFloat("play.outside_view_fade_width"));
    }
    snprintf(w, sizeof(w), "%.2f", g_fadeWindow);
    snprintf(sft, sizeof(sft), "%.2f", g_fadeSoft);
    g_fadeWindow = g_fadeSeenW = std::strtof(w, nullptr);  // what the file will say
    g_fadeSoft = g_fadeSeenS = std::strtof(sft, nullptr);
    ReleaseSRWLockExclusive(&g_lock);
    char ss[32];
    AcquireSRWLockShared(&g_lock);
    const float ssNow = g_ss >= 0.0f ? g_ss : static_cast<float>(live_config::Get()->GetFloat("vr.supersampling"));
    ReleaseSRWLockShared(&g_lock);
    snprintf(ss, sizeof(ss), "%.2f", ssNow);
    if (FILE* f = nullptr; _wfopen_s(&f, (entry::ModDir() + L"\\lhobvr-ss.txt").c_str(), L"w") == 0 && f) {
        fprintf(f, "%s\n", ss);  // the final value for the headset program
        fclose(f);
    }
    const bool ok = live_config::Save({{"play.outside_view_window", w}, {"play.outside_view_fade_width", sft}, {"vr.supersampling", ss}});
    LOG_I("tabletop: saved view window %s, edge %s, supersampling %s (next start)%s", w, sft, ss, ok ? "" : " - FAILED to write lhobvr.ini");
}

bool AdjustSupersampling(float delta) {
    bool hit = false;
    AcquireSRWLockExclusive(&g_lock);
    if (g_ss < 0.0f) g_ss = static_cast<float>(live_config::Get()->GetFloat("vr.supersampling"));
    g_ss = Clamp(g_ss + delta, 0.5f, 2.5f, hit);
    {   // tell the headset program (it rebuilds its eye pictures live); at most 5x a second
        static DWORD lastWrite = 0;
        static float written = -1.0f;
        const DWORD t = time_scale::RealTicks();
        if (std::fabs(g_ss - written) >= 0.01f && t - lastWrite >= 200) {
            lastWrite = t;
            written = g_ss;
            FILE* f = nullptr;
            if (_wfopen_s(&f, (entry::ModDir() + L"\\lhobvr-ss.txt").c_str(), L"w") == 0 && f) {
                fprintf(f, "%.2f\n", g_ss);
                fclose(f);
            }
        }
    }
    g_osdSince = time_scale::RealTicks();
    g_osdAsked = true;
    ReleaseSRWLockExclusive(&g_lock);
    return hit;
}

bool FadeReadout(float& window, float& soft, float& u, float& v, float& ss) {
    AcquireSRWLockShared(&g_lock);
    ss = g_ss >= 0.0f ? g_ss : static_cast<float>(live_config::Get()->GetFloat("vr.supersampling"));
    // elapsed time, not a deadline: safe however long the PC has been on
    const bool show = g_gameViewNow && g_osdAsked && time_scale::RealTicks() - g_osdSince < 3000;
    window = g_fadeWindow, soft = g_fadeSoft, u = g_osdU, v = g_osdV;
    ReleaseSRWLockShared(&g_lock);
    return show;
}

void ResetAdjust() {
    AcquireSRWLockExclusive(&g_lock);
    (g_inCutscene ? g_cutAdj : g_adj) = Adj{};
    ReleaseSRWLockExclusive(&g_lock);
    LOG_I("tabletop: table height, turn and scale reset to defaults");
}

void SaveAdjust() {
    AcquireSRWLockExclusive(&g_lock);
    if (g_inCutscene) {
        ReleaseSRWLockExclusive(&g_lock);
        LOG_I("tabletop: cutscene view adjusted (not saved: your own view is kept, the next cutscene starts at the default)");
        return;
    }
    char h[32], t[32], s[32];
    snprintf(h, sizeof(h), "%.3f", g_adj.heightM);
    snprintf(t, sizeof(t), "%.1f", g_adj.turnDeg);
    snprintf(s, sizeof(s), "%.4f", g_adj.scale);
    // what the file will say, so its reload is not taken as a new change
    g_adj = {std::strtof(h, nullptr), std::strtof(t, nullptr), std::strtof(s, nullptr)};
    g_adjSeen = g_adj;
    ReleaseSRWLockExclusive(&g_lock);
    const bool ok = live_config::Save({{"table.height_offset_m", h}, {"table.turn_deg", t}, {"table.world_scale", s}});
    LOG_I("tabletop: saved table height %s m, turn %s deg, scale %s%s", h, t, s, ok ? "" : " - FAILED to write lhobvr.ini");
}

namespace {
void PollAdjustFile() {
    static DWORD lastPoll = 0;
    const DWORD now = time_scale::RealTicks();
    if (now - lastPoll < 250) return;
    lastPoll = now;
    const std::wstring path = entry::ModDir() + L"\\lhobvr_adjust";
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return;
    char buf[128] = {};
    fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    DeleteFileW(path.c_str());
    float h = 0, t = 0, s = 1;
    if (strncmp(buf, "fade ", 5) == 0 && sscanf_s(buf + 5, "%f %f", &h, &t) == 2) {
        // "fade window_factor edge_delta": what the right stick does in the game-camera view
        const bool hit = AdjustFade(h, t);
        LOG_I("tabletop: test fade adjust x%.3f, %+.3f%s", h, t, hit ? " (hit a limit)" : "");
        SaveFade();
        return;
    }
    if (strncmp(buf, "away ", 5) == 0 && sscanf_s(buf + 5, "%f", &h) == 1) {
        // "away v": act as if the head were v (0..1) out of the play area for 5 s
        g_testAway = std::min(1.0f, std::max(0.0f, h));
        g_testAwaySince = now;
        LOG_I("tabletop: test away %.2f for 5 s", g_testAway);
        return;
    }
    if (strncmp(buf, "ss ", 3) == 0 && sscanf_s(buf + 3, "%f", &h) == 1) {
        // "ss delta": what the left stick does while adjusting
        const bool hit = AdjustSupersampling(h);
        LOG_I("tabletop: test supersampling %+.2f%s", h, hit ? " (hit a limit)" : "");
        SaveFade();
        return;
    }
    if (strncmp(buf, "reset", 5) == 0) {
        ResetAdjust();
    } else if (sscanf_s(buf, "%f %f %f", &h, &t, &s) == 3) {
        const bool hit = Adjust(h, t, s);
        LOG_I("tabletop: test adjust %.3f m, %.1f deg, x%.3f%s", h, t, s, hit ? " (hit a limit)" : "");
    } else {
        LOG_W("tabletop: lhobvr_adjust needs \"height_m turn_deg scale_factor\" or \"reset\"");
        return;
    }
    SaveAdjust();
}
}  // namespace

float SlideSpeed() {
    AcquireSRWLockShared(&g_lock);
    const float v = g_active ? g_speed : 0.0f;
    ReleaseSRWLockShared(&g_lock);
    return v;
}

}  // namespace lhobvr::tabletop
