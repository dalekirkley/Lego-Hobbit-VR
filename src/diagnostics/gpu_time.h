#pragma once
// diagnostics.gpu_spikes (BUG-015): how long the graphics card spends on each game
// frame, measured with the card's own timestamps; logs the spread every 10 s
// and each frame over 8 ms with its time.
struct IDirect3DDevice9;
namespace lhobvr::gpu_time {
void OnPresent(IDirect3DDevice9* dev);  // call just before the real Present
// kinds: 0 texture levels, 1 texture bytes, 2 buffer pieces, 3 buffer bytes, 4 new resources
void Note(int kind, long long amount);
void OnFirstWork(IDirect3DDevice9* dev);  // from SetViewport: the frame's first work
}  // namespace lhobvr::gpu_time
