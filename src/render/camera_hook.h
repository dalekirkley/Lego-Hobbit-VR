#pragma once

// Camera ownership (Stage 1). Hooks the game's "build view matrix" function
//   void __cdecl BuildView(float outView[16], const float cameraWorld[16])
// at LEGOHobbit.exe base + 0x112170 (build 475949). The same 16 opening bytes
// are Harry Potter's BuildView (0x9368F0 there), so the engine is the same.
// The game turns a camera's world matrix (rows right, up, forward, position)
// into its view matrix here, then computes view x projection from our result,
// so drawing and visibility tests follow whatever we hand back.
namespace lhobvr::camera_hook {

bool Install();             // checks the code bytes first; false = not hooked (logged)
bool Installed();
unsigned CallsLastFrame();   // BuildView calls in the last frame
unsigned CamerasLastFrame(); // distinct camera objects in the last frame
// The main scene camera's world matrix (before any change of ours) as of the
// last frame; false if there was none.
bool MainCameraWorld(float out[16]);
bool IconCameraWorld(float out[16]);  // the game's own camera its hearts are drawn with (the newest); false if none lately
// The point the game camera looks at (a matrix the game builds from
// exe+0x2A8EA8 each frame, about 2.3 units in front of the camera, upright).
// Candidate for the character's position; Stage 1 recon.
bool TargetWorld(float out[16]);
// The main camera's lens, from its projection matrix at record +0x100:
// vertical FOV in radians and picture height/width. False if not readable.
bool MainCameraLens(float& fovV, float& hOverW);
bool MainCameraDepth(float& a, float& e);  // stored depth = a + e / distance
// The main record's own lens (before the headset's): +0x340 / +0x348.
bool GameLens(float& fovV, float& hOverW);
bool UsedLens(float& fovV, float& hOverW);  // the main camera's lens as last drawn
unsigned StableCameras();   // camera records per frame, steady for 30 frames
unsigned StableCalls();     // BuildView calls per frame, steady for 30 frames
bool Letterboxed();         // the picture has black bars (cutscene)
bool InCutscene();
void NoteCinemaBars();     // the game drew its cinema bars in this picture (cutscene.bars_detect)
bool InLevelCutscene();
bool InCauldron();
bool InIntro();
bool FrontEnd();
bool CharacterPos(float out[3]);  // active character's feet (exe+0x10C2310); false in the front end            // no active character yet (logos to the first play)
bool NonInteractive();      // logos, intro, pause, front end
bool MapOpen();  // the map screen (Back / View Map in the pause menu) is open
unsigned EyeCamerasLastFrame();  // records given a headset eye's camera last frame
unsigned CameraThread();         // thread id that builds camera records (0 = none yet)
void OnPresent();           // once per frame, from Present
void DumpNextFrame();       // log every camera of the next frame (snapshot button)

// Pure rule, unit-tested: a HUD camera (3D icons on the HUD) has an unrotated
// world matrix within 2 units of the origin. Everything else is the scene.
inline bool IsHudCamera(const float w[16]) {
    auto eq = [](float a, float b) { return a - b < 0.001f && b - a < 0.001f; };
    const bool unrotated = eq(w[0], 1) && eq(w[1], 0) && eq(w[2], 0) && eq(w[4], 0) && eq(w[5], 1) &&
                           eq(w[6], 0) && eq(w[8], 0) && eq(w[9], 0) && eq(w[10], 1);
    const float d2 = w[12] * w[12] + w[13] * w[13] + w[14] * w[14];
    return unrotated && d2 <= 4.0f;
}

}  // namespace lhobvr::camera_hook
