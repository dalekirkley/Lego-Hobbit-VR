#pragma once
#include <windows.h>

#include <string>

namespace lhobvr::entry {

enum class Mode {
    Passthrough,  // mod steps aside: game runs exactly as stock (safe mode, VR off, unknown exe)
    Active,       // hooks installed
};

void SetModule(HMODULE self);   // from DllMain
void EnsureStarted();           // idempotent; first call does all start-up work
Mode GetMode();
const char* ModeReason();       // why we're in this mode (for logs/status)
bool KnownBuild();              // game exe matched a known build hash (game-specific hooks allowed)
std::wstring ModDir();          // folder our d3d9.dll lives in (the game folder)
void Shutdown();

}  // namespace lhobvr::entry
