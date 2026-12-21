#pragma once
// Stutter probe (diagnostics.hitch_probe): see hitch_probe.cpp.
struct IDirect3DDevice9;

namespace lhobvr::hitch_probe {

void Install(IDirect3DDevice9* dev, bool reconHooksShaders);  // after CreateDevice
void OnPresent(double modMs);
// BUG-008 frame parts (drawing thread): the mod's work after the headset copy,
// the real Present call and the even frame clock, for the missed-frame log.
void NoteModAfterBridge(double ms);
void NotePresent(double presentMs, double clockMs);
void LastParts(double& modAfterBridgeMs, double& presentMs, double& clockMs);

// (Harry Potter: called by shader_pairs, which owned the D3DXCompileShader hook; The Hobbit's probe times D3DCompile itself.) `ms` is how
// long the caller was actually held up.
void NoteCompile(double ms, const char* profile);
// dev.shader_dump: write one compile request to lhobvr-shaderdump\ (local analysis only)
void DumpCompile(const char* src, unsigned len, const void* defs, const char* fn, const char* prof, unsigned long fl,
                 double ms, long hr);  // right before the real Present; modMs = the mod's own work this Present

}  // namespace lhobvr::hitch_probe
