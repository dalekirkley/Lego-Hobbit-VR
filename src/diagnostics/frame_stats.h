#pragma once
// How fast is the game? Every 5 s one log line:
//   speed: 143.2 fps | frame ms avg/p50/p99/max | game = time between two
//   Presents, present = time inside Present (waiting for the graphics card or
//   the monitor) | gpu = graphics card time (diagnostics.gpu_time) | free
//   address space (the 32-bit limit).
struct IDirect3DDevice9;

namespace lhobvr::frame_stats {

void BeforePresent(IDirect3DDevice9* dev);
void AfterPresent(IDirect3DDevice9* dev);
void OnDeviceLost();
// Time the mod spent in its own Present work this frame (BUG-003: is the mod
// part of the unevenness?).
void AddModMs(double ms);  // before Reset: let go of the timer queries

}  // namespace lhobvr::frame_stats
