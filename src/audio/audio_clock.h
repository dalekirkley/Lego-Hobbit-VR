#pragma once
// BUG-015: smooth the sound play position the game may time cutscenes by
// (cutscene.smooth_audio_clock), and count how the game reads it
// (diagnostics.audio_clock).
namespace lhobvr::audio_clock {
void Install();   // once, at device creation
void LogStats();  // every Present; logs every 10 s
}  // namespace lhobvr::audio_clock
