#pragma once
// vr.d3d9ex: stand-ins for D3DPOOL_MANAGED resources on the game's D3D9Ex
// device (see ex_pools.cpp).
struct IDirect3DDevice9;
namespace lhobvr::ex_pools {
bool Install(IDirect3DDevice9* dev);  // right after the Ex device is created, before any other device hook
void LogStats();
// developer check: log the game's return addresses found on the stack from here up
void LogCallers(const char* what, const void* const* sp);
void OnPresent();  // drawing thread, every Present: send filled textures (render.texture_staging)
// Since the last call: stand-ins created, ms creating them, ms in the game's locks/unlocks (BUG-008)
void TakeFrame(int& creates, double& createMs, double& lockMs);
}  // namespace lhobvr::ex_pools
