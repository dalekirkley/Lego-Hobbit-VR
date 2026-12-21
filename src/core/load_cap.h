#pragma once
// perf.no_loading_cap: see load_cap.cpp (Harry Potter's BUG-008 fix, The Hobbit's D-019).
namespace lhobvr::load_cap {
void Install();    // after the device is made (checks the game's code first)
void OnPresent();  // applies the flag live
}  // namespace lhobvr::load_cap
