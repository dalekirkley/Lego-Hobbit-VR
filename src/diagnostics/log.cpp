#include "diagnostics/log.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace lhobvr::log {
namespace {
std::mutex g_mutex;
FILE* g_file = nullptr;
std::atomic<int> g_level{static_cast<int>(Level::Info)};
const char* kNames[] = {"ERROR", "WARN ", "INFO ", "DEBUG"};
}  // namespace

void Open(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file) return;
    g_file = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
}

void SetLevel(Level level) { g_level = static_cast<int>(level); }

Level ParseLevel(const std::string& n) {
    if (n == "error") return Level::Error;
    if (n == "warn") return Level::Warn;
    if (n == "debug") return Level::Debug;
    return Level::Info;
}

void Write(Level level, const char* fmt, ...) {
    if (static_cast<int>(level) > g_level.load()) return;
    char msg[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    SYSTEMTIME t;
    GetLocalTime(&t);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_file) return;
    fprintf(g_file, "%02d:%02d:%02d.%03d [%s] [t%lu] %s\n", t.wHour, t.wMinute, t.wSecond,
            t.wMilliseconds, kNames[static_cast<int>(level)], GetCurrentThreadId(), msg);
    fflush(g_file);  // crash-safe: every line hits disk
}

}  // namespace lhobvr::log
