// Mod start-up: runs once, on the game's first Direct3DCreate9 call.
// Decides whether the mod is Active or steps aside (Passthrough):
//   1. Safe-mode file present (lhobvr_safe_mode or lhobvr_safe_mode.txt) -> Passthrough
//   2. features.vr_enabled = false                                       -> Passthrough
//   3. Game exe not a known build and core.allow_unknown_exe = false    -> Passthrough
// Otherwise Active. Passthrough still logs, so we can always see why.
#include "core/entry.h"
#include "core/game_settings.h"
#include "vr/xr_bridge.h"
#include "core/test_profile.h"

#include <MinHook.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/version_check.h"
#include "diagnostics/crash_log.h"
#include "diagnostics/log.h"

#ifndef LHOBVR_VERSION
#define LHOBVR_VERSION "dev"
#endif

namespace lhobvr::entry {
namespace {
HMODULE g_self = nullptr;
std::once_flag g_once;
Mode g_mode = Mode::Passthrough;
const char* g_reason = "not started";
bool g_knownBuild = false;
std::wstring g_dir;

std::wstring ModulePath(HMODULE m) {
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(m, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

std::wstring DirOf(const std::wstring& p) {
    const size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? L"." : p.substr(0, s);
}

std::string Narrow(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}

bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Keep the previous session's log (named by when it ended) in lhobvr-logs\,
// next to the headset host's logs; the newest 20 are kept.
void ArchivePreviousLog(const std::wstring& log) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(log.c_str(), GetFileExInfoStandard, &a)) return;
    const std::wstring dir = g_dir + L"\\lhobvr-logs";
    CreateDirectoryW(dir.c_str(), nullptr);
    FILETIME local{};
    SYSTEMTIME t{};
    FileTimeToLocalFileTime(&a.ftLastWriteTime, &local);
    FileTimeToSystemTime(&local, &t);
    wchar_t name[64];
    swprintf_s(name, L"\\game-%04u%02u%02u-%02u%02u%02u.log", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    MoveFileExW(log.c_str(), (dir + name).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    std::vector<std::wstring> old;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\game-*.log").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do old.push_back(fd.cFileName);
    while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(old.begin(), old.end());  // names sort by time
    for (size_t i = 0; i + 60 < old.size(); ++i) DeleteFileW((dir + L"\\" + old[i]).c_str());
}

void Start() {
    g_dir = DirOf(ModulePath(g_self));
    ArchivePreviousLog(g_dir + L"\\lhobvr.log");
    log::Open(g_dir + L"\\lhobvr.log");
    LOG_I("LEGO Hobbit VR %s starting (Stage 0: proxy + diagnostics)", LHOBVR_VERSION);
    LOG_I("mod dll: %s", Narrow(ModulePath(g_self)).c_str());

    const std::wstring exe = ModulePath(nullptr);
    LOG_I("game exe: %s", Narrow(exe).c_str());

    live_config::Start(g_dir + L"\\lhobvr.ini");
    test_profile::LogResult();
    game_settings::LogResult();
    const auto cfg = live_config::Get();
    crash_log::Install();

    const std::string sha = Sha256File(exe);
    const ::lhobvr::KnownBuild* build = FindKnownBuild(sha);
    g_knownBuild = build != nullptr;
    LOG_I("game exe sha256: %s (%s)", sha.empty() ? "<failed>" : sha.c_str(),
          build ? build->name : "UNKNOWN BUILD");

    if (Exists(g_dir + L"\\lhobvr_safe_mode") || Exists(g_dir + L"\\lhobvr_safe_mode.txt")) {
        g_reason = "safe-mode file present";
    } else if (!cfg->GetBool("features.vr_enabled")) {
        g_reason = "features.vr_enabled = false";
    } else if (!build && !cfg->GetBool("core.allow_unknown_exe")) {
        g_reason = "unknown game build (set core.allow_unknown_exe = true to override)";
    } else if (MH_Initialize() != MH_OK) {
        g_reason = "MinHook failed to initialise";
    } else {
        g_mode = Mode::Active;
        g_reason = build ? "known build" : "unknown build, override on";
    }
    LOG_I("mode: %s (%s)", g_mode == Mode::Active ? "ACTIVE" : "PASSTHROUGH - game runs stock", g_reason);
}
}  // namespace

void SetModule(HMODULE self) { g_self = self; }
void EnsureStarted() { std::call_once(g_once, Start); }
Mode GetMode() { return g_mode; }
const char* ModeReason() { return g_reason; }
bool KnownBuild() { return g_knownBuild; }
std::wstring ModDir() { return g_dir; }

void Shutdown() {
    LOG_I("unloading");
    xr_bridge::Shutdown();
    live_config::Stop();
}

}  // namespace lhobvr::entry
