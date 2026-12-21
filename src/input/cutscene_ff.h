#pragma once
// Hold-to-fast-forward cutscenes (Stage 3, D-008; flag cutscene.fast_forward_hold,
// default on, needs game restart). The game has no skip control (D-006), so
// while the player holds `cutscene.fast_forward_button` *and* the game is not
// in gameplay (no HUD portraits: fewer than 15 cameras per frame, steady for
// half a second), the game clock runs `cutscene.fast_forward_speed` times
// faster. Letting go, or gameplay starting, returns to normal speed at once.
// cutscene.fast_forward_story_only (default on, user 2026-12-15): only in story
// cutscenes (their camera pattern, 12-15 views / 7 cameras) and only after the
// player has had control once - not the opening intro (same pattern as a
// cutscene, but before any gameplay), title, menus or the loading cauldron.
// Head tracking is unaffected (separate VR host process, own clock) and the
// table uses the real clock (time_scale::RealQpc).
namespace lhobvr::cutscene_ff {

void OnPresent();  // once per frame, before time_scale::OnPresent
bool Active();     // fast-forwarding this frame

}  // namespace lhobvr::cutscene_ff
