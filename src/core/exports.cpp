// Pass-through stubs for every d3d9.dll export we don't intercept.
// Each stub loads its ordinal into EAX and jumps to a dispatcher that resolves
// the real system function (once) and jumps to it with the caller's stack
// untouched, so the stub works for any signature and calling convention.
// Pattern adapted from fear-vr src/proxy32/proxy_exports.cpp (MIT).
#include <windows.h>

#include "core/system_d3d9.h"

#if !defined(_M_IX86)
#error "The d3d9 proxy must be built as 32-bit x86 (the game is 32-bit)."
#endif

namespace {
FARPROC g_resolved[64] = {};

void FatalMissing(unsigned ordinal) {
    wchar_t msg[256];
    wsprintfW(msg,
              L"LEGO Hobbit VR: Windows' d3d9.dll is missing function #%u (error %lu).\n"
              L"Delete d3d9.dll from the game folder to play without the mod.",
              ordinal, lhobvr::SystemD3D9LoadError());
    MessageBoxW(nullptr, msg, L"LEGO Hobbit VR", MB_ICONERROR);
    ExitProcess(1);
}
}  // namespace

extern "C" FARPROC __stdcall lhob_resolve(unsigned ordinal) {
    if (ordinal >= 64) FatalMissing(ordinal);
    FARPROC p = g_resolved[ordinal];
    if (!p) {
        p = lhobvr::SystemD3D9Ordinal(ordinal);
        if (!p) FatalMissing(ordinal);
        g_resolved[ordinal] = p;
    }
    return p;
}

extern "C" __declspec(naked) void lhob_dispatch() {
    __asm {
        pushad                 // save all registers; saved EAX lands at [esp+28]
        push eax               // ordinal
        call lhob_resolve       // stdcall: pops its argument
        mov [esp + 28], eax    // overwrite saved EAX with the target address
        popad
        jmp eax                // tail-jump: real function returns to the game
    }
}

#define LHOB_STUB(n)                                   \
    extern "C" __declspec(naked) void lhob_stub_##n() { \
        __asm { mov eax, n }                          \
        __asm { jmp lhob_dispatch }                    \
    }

LHOB_STUB(16) LHOB_STUB(17) LHOB_STUB(18) LHOB_STUB(19) LHOB_STUB(20) LHOB_STUB(21)
LHOB_STUB(22) LHOB_STUB(23) LHOB_STUB(24) LHOB_STUB(25) LHOB_STUB(26) LHOB_STUB(27)
LHOB_STUB(28) LHOB_STUB(29) LHOB_STUB(30) LHOB_STUB(31) LHOB_STUB(32) LHOB_STUB(33)
LHOB_STUB(34) LHOB_STUB(35) LHOB_STUB(36) LHOB_STUB(38)
