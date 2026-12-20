// diagnostics.crash_log (default on): when the game crashes, write what we can
// into lhobvr.log - exception, registers, the module each address belongs to,
// and every stack value that points into code (a rough call stack) - plus a
// small minidump in lhobvr-logs\. Then let Windows handle the crash as before.
#include "diagnostics/crash_log.h"

#include <windows.h>
#include <dbghelp.h>

#include <cstdio>
#include <string>

#include "core/config.h"
#include "core/entry.h"
#include "diagnostics/log.h"

namespace lhobvr::crash_log {
namespace {

LPTOP_LEVEL_EXCEPTION_FILTER g_prev = nullptr;
volatile LONG g_inside = 0;
bool g_on = false;

// "module+offset" for an address, or "" if it is in no loaded module.
bool Describe(DWORD addr, char* out, size_t n) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(static_cast<uintptr_t>(addr)), &m) ||
        !m) {
        snprintf(out, n, "%08lX (no module)", addr);
        return false;
    }
    char path[MAX_PATH] = {};
    GetModuleFileNameA(m, path, MAX_PATH);
    const char* name = strrchr(path, '\\');
    name = name ? name + 1 : path;
    snprintf(out, n, "%08lX %s+%lX", addr, name, addr - static_cast<DWORD>(reinterpret_cast<uintptr_t>(m)));
    return true;
}

bool IsCode(DWORD addr) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<void*>(static_cast<uintptr_t>(addr)), &mbi, sizeof(mbi))) return false;
    return mbi.State == MEM_COMMIT && (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                                                      PAGE_EXECUTE_WRITECOPY)) != 0 && mbi.Type == MEM_IMAGE;
}

void WriteDump(EXCEPTION_POINTERS* ep) {
    using Dump_t = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                 PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
    HMODULE dh = LoadLibraryW(L"dbghelp.dll");
    const auto dump = dh ? reinterpret_cast<Dump_t>(GetProcAddress(dh, "MiniDumpWriteDump")) : nullptr;
    if (!dump) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[64];
    swprintf(name, 64, L"\\lhobvr-logs\\crash-%04u%02u%02u-%02u%02u%02u.dmp", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
             t.wSecond);
    const std::wstring path = entry::ModDir() + name;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    MINIDUMP_EXCEPTION_INFORMATION mei{GetCurrentThreadId(), ep, FALSE};
    const BOOL ok = dump(GetCurrentProcess(), GetCurrentProcessId(), f,
                         static_cast<MINIDUMP_TYPE>(MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory |
                                                    MiniDumpWithThreadInfo),
                         &mei, nullptr, nullptr);
    CloseHandle(f);
    LOG_E("crash: minidump %s (%ls)", ok ? "written" : "FAILED", path.c_str());
}

LONG WINAPI Filter(EXCEPTION_POINTERS* ep) {
    if (InterlockedExchange(&g_inside, 1) == 0 && ep && ep->ExceptionRecord && ep->ContextRecord) {
        const EXCEPTION_RECORD& r = *ep->ExceptionRecord;
        const CONTEXT& c = *ep->ContextRecord;
        char where[200];
        Describe(c.Eip, where, sizeof(where));
        LOG_E("crash: exception 0x%08lX at %s, thread %lu", r.ExceptionCode, where, GetCurrentThreadId());
        if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters >= 2)
            LOG_E("crash: %s address %08lX", r.ExceptionInformation[0] == 8 ? "executing"
                                             : r.ExceptionInformation[0] == 1 ? "writing" : "reading",
                  static_cast<DWORD>(r.ExceptionInformation[1]));
        LOG_E("crash: eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX ebp=%08lX esp=%08lX", c.Eax, c.Ebx,
              c.Ecx, c.Edx, c.Esi, c.Edi, c.Ebp, c.Esp);
        // rough call stack: stack values that point into loaded code
        const DWORD* sp = reinterpret_cast<const DWORD*>(static_cast<uintptr_t>(c.Esp));
        int found = 0;
        for (int i = 0; i < 1024 && found < 32; ++i) {
            DWORD v = 0;
            __try {
                v = sp[i];
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                break;
            }
            if (!IsCode(v)) continue;
            char d[200];
            Describe(v, d, sizeof(d));
            LOG_E("crash: stack[+%03X] %s", i * 4, d);
            ++found;
        }
        WriteDump(ep);

    }
    return g_prev ? g_prev(ep) : EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void Install() {
    if (!live_config::Get()->GetBool("diagnostics.crash_log")) return;
    const LPTOP_LEVEL_EXCEPTION_FILTER prev = SetUnhandledExceptionFilter(&Filter);
    if (prev != &Filter) {
        if (g_on && prev) LOG_W("crash_log: another crash filter (%p) had replaced ours - ours is back, theirs still runs after", prev);
        if (prev) g_prev = prev;
    }
    if (!g_on) LOG_I("crash_log: on (a crash writes details here and a minidump to lhobvr-logs)");
    g_on = true;
}

}  // namespace lhobvr::crash_log
