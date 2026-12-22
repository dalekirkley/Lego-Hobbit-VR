#pragma once
// BUG-015: smooth the sound play position the game may time cutscenes by
// (cutscene.smooth_audio_clock), and count how the game reads it
// (diagnostics.audio_clock).
namespace lhobvr::audio_clock {
void Install();   // once, at device creation
void LogStats();  // every Present; logs every 10 s
// Hold-to-fast-forward: cutscenes and the intro follow the sound, so the play
// position the game reads runs this much faster (1 = normal). Sound is untouched.
void SetFastForward(double speed);
}  // namespace lhobvr::audio_clock
