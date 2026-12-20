#pragma once
#include <windows.h>

namespace lhobvr {

// The real d3d9.dll from the Windows system folder (SysWOW64 for this 32-bit
// game). Loaded lazily on first use, never inside DllMain.
HMODULE SystemD3D9();
FARPROC SystemD3D9Proc(const char* name);
FARPROC SystemD3D9Ordinal(unsigned ordinal);
DWORD SystemD3D9LoadError();

}  // namespace lhobvr
