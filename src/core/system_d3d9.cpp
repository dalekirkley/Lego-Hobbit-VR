// Approach adapted from fear-vr src/proxy32/system_d3d9.cpp (MIT, F.E.A.R. VR contributors).
#include "core/system_d3d9.h"

namespace lhobvr {
namespace {
INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
HMODULE g_module = nullptr;
DWORD g_error = ERROR_SUCCESS;

BOOL CALLBACK Load(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t path[MAX_PATH];
    const UINT n = GetSystemDirectoryW(path, MAX_PATH);  // WOW64 maps this to SysWOW64
    if (n == 0 || n + 10 >= MAX_PATH) {
        g_error = n == 0 ? GetLastError() : ERROR_INSUFFICIENT_BUFFER;
        return TRUE;
    }
    wcscat_s(path, L"\\d3d9.dll");
    g_module = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!g_module) g_error = GetLastError();
    return TRUE;
}
}  // namespace

HMODULE SystemD3D9() {
    InitOnceExecuteOnce(&g_once, Load, nullptr, nullptr);
    return g_module;
}

FARPROC SystemD3D9Proc(const char* name) {
    HMODULE m = SystemD3D9();
    return m ? GetProcAddress(m, name) : nullptr;
}

FARPROC SystemD3D9Ordinal(unsigned ordinal) {
    HMODULE m = SystemD3D9();
    return m ? GetProcAddress(m, MAKEINTRESOURCEA(ordinal)) : nullptr;
}

DWORD SystemD3D9LoadError() {
    (void)SystemD3D9();
    return g_error;
}

}  // namespace lhobvr
