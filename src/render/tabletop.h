#pragma once
// Tabletop view (Stage 1, flag features.tabletop). The game world is shown as a
// diorama on a table in front of a seated viewer:
//   - the table follows the active character (smoothed, with a dead zone;
//     jumps instead of gliding when the character teleports / level changes)
//   - the table's heading is locked (taken from the game camera when the table
//     jumps), so game camera swings, shake and roll never reach the viewer
//   - with the headset (Stage 2) each frame is drawn from one eye's real pose;
//     the table is placed in the room table.preview_distance_m ahead of and
//     table.preview_height_m below the head when the headset first reports a
//     pose (and again on a SteamVR recenter or the trigger file lhobvr_recenter)
//   - without the headset the viewer's head is a fixed "preview" pose at that
//     same spot, looking at the table centre.
// HUD 3D cameras (portraits, hearts) are left alone.
namespace lhobvr::tabletop {

int FrameEye();
bool FrameHudAside();  // flat cinema mode, squeezed 16:9 picture: its HUD goes on the panel
bool FramePairInOne();  // vr.second_eye = from_depth: that eye's picture makes the whole pair
bool CinemaPlay();   // play.cinema: playing (not a menu, map or cutscene) on the cinema screen
bool MovieActive();  // cutscene.screen_3d: the game is drawing 3D movie frames for the flat screen
unsigned ViewGeneration();  // BUG-019: +1 each time the eye camera for the next frame is set
unsigned LastReplaceGeneration();  // generation the last Replace() used  // eye (0 left, 1 right) the game is drawing now; -1 flat / not in the headset view
void OnPresent();  // once per frame, after xr_bridge::OnPresent: update table, build next view

bool Active();     // override cameras this frame?

// Lens for the coming frame when it is a headset eye: vertical FOV (radians)
// and height/width ratio. False: leave the game's own lens.
bool Lens(float& fovV, float& hOverW);
// Game-camera view (play.view = game_camera) is what the headset shows now.
bool GameViewActive();
// diagnostics.motion_trace: the eye camera built for the next frame (world matrix)
void LastView(float out[16]);
// The outside-view fade, adjusted in VR: window x factor, edge + delta. True
// at a limit. Shows the values on screen for 3 s.
bool AdjustFade(float windowFactor, float softDelta);
void ShowFadeValues();
void ResetFade();
void SaveFade();  // to lhobvr.ini
// Values to show on screen now (false: nothing to show); u, v = where in the
// eye picture (0..1) the game camera's centre is.
bool FadeReadout(float& window, float& soft, float& u, float& v, float& ss);
// vr.supersampling, adjusted in VR (left stick while holding the adjust grip);
// saved with the fade values, used from the next start. True at a limit.
bool AdjustSupersampling(float delta);

// Replace one BuildView input camera. `frameMain` is this frame's main scene
// camera as the game made it; cameras that differ from it (e.g. a pass offset
// along the view) keep their offset relative to the new camera.
void Replace(const float* gameCam, const float* frameMain, float* out);

// Re-place the table in front of the head on the next headset frame
// (controller L3+R3 held, or the trigger file lhobvr_recenter).
void RequestRecenter();

// For the stick fix: current table heading and the game camera heading.
bool Headings(float& tableYaw, float& gameYaw);

// Stage 4: the player's table adjustments (table.height_offset_m,
// table.turn_deg, table.world_scale), changed in VR by holding the adjust
// button (input side: xinput_hook). Height moves the table up/down in the
// room, turn spins the model in place around the table centre (limited by
// table.turn_limit_deg), scale grows/shrinks it around the table centre.
// Returns true if a limit stopped the change (for a haptic tick).
bool Adjust(float heightDeltaM, float turnDeltaDeg, float scaleFactor);
void ResetAdjust();  // back to the defaults
void SaveAdjust();   // write the current values into lhobvr.ini

// How fast the model is sliding under the viewer as the table follows the
// character (room metres per second, smoothed; 0 when the view is off).
float SlideSpeed();

}  // namespace lhobvr::tabletop
