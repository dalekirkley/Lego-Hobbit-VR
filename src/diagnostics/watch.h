#pragma once
#include <cstdint>

// Developer tool: hardware data-write watchpoints (x86 debug registers DR0-DR3).
// Records which game instructions write to up to 4 addresses, with a short
// return-address trail, and logs them. Used by Stage 1 recon to find the code
// that writes the camera matrices. Never enabled in normal play.
namespace lhobvr::watch {

// Arms watchpoints on every thread of the process for `frames` Present calls,
// then disarms and logs the unique writers. addrs[i] == 0 = unused slot.
void Arm(const uintptr_t addrs[4], const char* const labels[4], int frames);
void OnPresent();  // counts down and disarms + reports
bool Active();
void SetDrawCounter(uint32_t (*fn)());  // lets hits record when in the frame they happened

}  // namespace lhobvr::watch
