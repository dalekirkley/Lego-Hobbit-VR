#pragma once
#include <cstdint>

// Exported (LhobVr_GetStatus) so the test harness can check what the mod did
// without parsing the log. Plain C layout; bump `size` when adding fields.
struct LhobVrStatus {
    uint32_t size;
    uint32_t active;          // 1 = hooks installed, 0 = passthrough
    uint32_t deviceHooked;    // 1 = CreateDevice seen and Present hooked
    uint32_t framesPresented;
    uint32_t markersDrawn;
    uint32_t resets;
};

extern "C" void __stdcall LhobVr_GetStatus(LhobVrStatus* out);
