#pragma once
// Stage 2: the 32-bit side of the headset bridge (fear-vr protocol v6, MIT).
//
// The 64-bit host (lhobvr-host.exe, fear-vr's OpenXR host) publishes a render
// request per headset frame: where each eye is and how wide it sees. The game
// draws the eyes on alternate frames (left, right, left, ...); after each
// frame we copy the back buffer into a shared texture for that eye and, once
// both eyes of one request are in, hand the pair to the host. Old-style D3D9
// devices can't share GPU textures, so the copy goes through system memory
// into a small D3D9Ex helper device (fear-vr's documented "classic D3D9" path,
// flagged CPU_FALLBACK).
//
// Outside gameplay (menus, loading, intro) the same frame goes to both eyes
// and the host shows it on a flat floating screen.
#include <cstdint>

#include "protocol.h"

struct IDirect3DDevice9;

namespace lhobvr::xr_bridge {

void OnDeviceCreated(IDirect3DDevice9* gameDevice);  // starts IPC + host (features.vr_enabled)
void OnPresent(IDirect3DDevice9* gameDevice);        // before the real Present
void PollPublish();                                  // vr.publish_when_ready: hand over a pair the GPU has finished (device thread)
void OnPreReset();                                   // the back buffer is about to change
void Shutdown();

// What the NEXT frame should draw. valid=false: no headset, draw the flat view.
struct EyeTarget {
    bool valid = false;
    bool stereo = false;      // false: flat screen (both eyes get the same image)
    int eye = 0;              // 0 left, 1 right
    bool movie = false;       // stereo pair for the flat screen (cutscene.screen_3d), not for the headset view
    bool second = false;      // second eye of its pair
    bool pairInOne = false;   // vr.second_eye = from_depth: no second eye comes, the mod makes it
    float otherPos[3] = {};   // the other eye's place
    float pos[3] = {};        // OpenXR pose of that eye (metres, right-handed)
    float quat[4] = {0, 0, 0, 1};
    float fov[4] = {};        // left, right, up, down (radians)
    float headPos[3] = {};    // mid-point between the eyes
    uint32_t recenterGeneration = 0;
    // vr.headset_clock: when this frame's picture will be shown in the headset
    // (OpenXR ns; the second eye of a pair gets half a headset frame later) and
    // the shortest step the next frame can take. 0 = unknown.
    uint64_t displayNs = 0;
    uint64_t minNextNs = 0;
    bool pairClock = false;   // vr.pair_clock: game time follows displayNs, whatever vr.headset_clock says
};
EyeTarget NextEye();

// The game wants stereo for the coming frames (gameplay view is active).
void SetWantStereo(bool want);
// cutscene.screen_3d: pairs from now on are 3D movie frames shown on the flat
// screen; crop = share of the width the host cuts off per eye. 0 = not a movie.
void SetWantMovie(float crop);
// play.cinema: the game is being played on the cinema screen (not a menu or cutscene)
void SetCinemaPlay(bool on);
void SetFrameShape(float heightToWidth);  // the picture now being made is to be shown at this shape (0 = its own; host patch 0030)
// play.outside_view_fade: what the host darkens in this eye's picture -
// q rotates eye view space into game-camera space; tans are tan(half fov).
void SetEyeFade(int eye, bool on, const float q[4], float gameTanX, float gameTanY, float width, float eyeTanX,
                float eyeTanY, float window = 1.0f, float away = 0.0f, bool level = false, float pitch = 0.0f);
bool StereoActive();  // the game is drawing alternate eyes for the headset now
bool HeadsetPaced();  // the headset sets the game's frame rhythm (3D, or the flat screen with vr.flat_pace)

bool HostConnected();

// Latest controller state from the host (Stage 3). False: no host, headset
// not focused, or no new sample for 250 ms. Any thread.
const char* InputStatus();  // why ReadInput last failed (or "ok"), for the log
bool ReadInput(FearVrInputState& out);
// Rumble: FEARVR_HAND_MASK_* (physical controllers), strength 0..1, seconds.
// A newer request replaces an older one.
void Haptic(uint32_t handMask, float amplitude, float seconds);
const char* StatusText();  // for the SMOKE line

}  // namespace lhobvr::xr_bridge
