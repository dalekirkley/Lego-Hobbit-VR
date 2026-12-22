#pragma once
// Slow-frame sampler (diagnostics.slow_frame_sampler, BUG-015): a helper thread
// looks at where the game's drawing thread is every millisecond; when a frame
// takes far longer than usual, the places it spent that frame in are logged.
namespace lhobvr::slow_frame {
void OnPresent();  // drawing thread, top of every Present
}  // namespace lhobvr::slow_frame
