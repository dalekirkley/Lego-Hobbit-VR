#pragma once
// Stage 2: the game in 3D from the game camera (play.view = game_camera, the
// default design; the table-top view comes in a later stage).
//
// Once per frame (after xr_bridge::OnPresent and camera_hook::OnPresent) this
// decides whether the coming frame is drawn for one headset eye, takes that
// eye's pose and field of view from the bridge, and works out the camera the
// game should draw with: your head sits where the game camera is, facing its
// heading (the horizon stays level), and moves with you 1 m -> 1/play.world_scale
// game units. The camera hook puts that camera and the eye's lens into the
// game's camera records. Menus, logos and loading screens (no scene camera)
// go to the flat screen instead.
namespace lhobvr::stereo_view {

void OnPresent();
bool Active();                              // replace the scene cameras in the coming frame
int FrameEye();                             // eye the coming frame is for (0 left, 1 right), -1 = not 3D
bool EyeCamera(float out[16]);              // camera world matrix for the coming frame
bool Lens(float& fovV, float& hOverW);      // the eye's lens (vertical FOV, height/width)
void RequestRecenter();                     // next 3D frame: your head now = the game camera

}  // namespace lhobvr::stereo_view
