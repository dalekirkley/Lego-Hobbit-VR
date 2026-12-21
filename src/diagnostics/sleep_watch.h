#pragma once
// Sleep watch (diagnostics, BUG-008): see sleep_watch.cpp.
namespace lhobvr::sleep_watch {
void Install();        // after the device is made, on the drawing thread
double TakeSleptMs();  // drawing thread: ms the game slept since the last call
}  // namespace lhobvr::sleep_watch
