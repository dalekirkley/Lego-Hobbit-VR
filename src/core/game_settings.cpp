#include "core/game_settings.h"

#include <cstdio>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/pcconfig.h"
#include "diagnostics/log.h"
#include "schema_gen.h"

namespace lhobvr::game_settings {
namespace {

unsigned g_vrW = 0, g_vrH = 0;
bool g_inGame = false;
std::vector<std::string> g_lines;  // what happened, logged later by LogResult

bool ReadAll(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart < (1 << 20);
    if (ok) {
        out.resize(static_cast<size_t>(size.QuadPart));
        DWORD got = 0;
        ok = out.empty() || (ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) && got == out.size());
    }
    CloseHandle(h);
    return ok;
}

bool WriteAll(const std::wstring& path, const std::string& text) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    const bool ok = text.empty() || (WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &put, nullptr) && put == text.size());
    CloseHandle(h);
    return ok;
}

bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// %APPDATA%\Warner Bros. Interactive Entertainment\LEGO The Hobbit\pcconfig.txt
std::wstring PlayerPcConfig() {
    wchar_t appdata[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return std::wstring(appdata) + L"\\Warner Bros. Interactive Entertainment\\LEGO The Hobbit\\pcconfig.txt";
}

}  // namespace

void ApplyEarly(HMODULE self) {
    wchar_t buf[MAX_PATH * 2];
    const DWORD len = GetModuleFileNameW(self, buf, MAX_PATH * 2);
    std::wstring dir(buf, len);
    dir = dir.substr(0, dir.find_last_of(L"\\/"));

    // Only inside the game itself (test programs load this DLL too).
    const DWORD exeLen = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    const std::wstring exe(buf, exeLen);
    const std::wstring exeName = exe.substr(exe.find_last_of(L"\\/") + 1);
    if (lstrcmpiW(exeName.c_str(), L"LEGOHobbit.exe") != 0) {
        g_lines.push_back("game settings: not the game exe - pcconfig.txt left alone");
        return;
    }
    g_inGame = true;

    constexpr size_t kCount = sizeof(kSchema) / sizeof(kSchema[0]);
    std::string iniText;
    std::vector<std::string> warnings;
    const Config cfg = ReadAll(dir + L"\\lhobvr.ini", iniText) ? Config::Parse(iniText, kSchema, kCount, warnings)
                                                              : Config::Defaults(kSchema, kCount);
    // Mod off or safe mode: every flag counts as off, so the player's values go back.
    const bool modOn = cfg.GetBool("features.vr_enabled") && !Exists(dir + L"\\lhobvr_safe_mode") &&
                       !Exists(dir + L"\\lhobvr_safe_mode.txt");

    // dev.test_profile: the test runs' own folder (test_profile.h); its pcconfig
    // and originals stay there, apart from the player's.
    const bool test = cfg.GetBool("dev.test_profile");
    const std::wstring path =
        test ? dir + L"\\lhobvr-test-profile\\Warner Bros. Interactive Entertainment\\LEGO The Hobbit\\pcconfig.txt"
             : PlayerPcConfig();
    const std::wstring origPath = test ? dir + L"\\lhobvr-test-profile\\lhobvr-game-settings.txt"
                                       : dir + L"\\lhobvr-game-settings.txt";
    std::string text;
    if (path.empty() || !ReadAll(path, text)) {
        g_lines.push_back("game settings: pcconfig.txt not found or not readable (game not run yet?) - nothing changed");
        return;
    }
    std::string origText;
    ReadAll(origPath, origText);
    auto originals = pcconfig::ParseOriginals(origText);
    const auto originalsBefore = originals;

    // vr.render_resolution: the game's picture size, 16:9 (menus and the HUD
    // are laid out for it). "steamvr": SteamVR's recommended eye height x
    // vr.supersampling; the headset program writes the recommendation to
    // lhobvr-eye-size.txt each run, the first run ever uses 2216 (Steam Frame).
    const std::string& res = cfg.GetString("vr.render_resolution");
    unsigned gw = res == "1440p" ? 2560 : res == "4k" ? 3840 : res == "5k" ? 5120 : 0;
    unsigned gh = res == "1440p" ? 1440 : res == "4k" ? 2160 : res == "5k" ? 2880 : 0;
    // "4x3": the same height, but less wide: the wide picture is squeezed into the
    // square eye view anyway (standalone Steam Frame: 25% less to draw). Not square:
    // the game cuts the sides of its menus off in anything narrower than 4:3.
    const bool narrow = res == "4x3";
    if (res == "steamvr" || narrow) {
        unsigned rw = 0, rh = 0;
        FILE* f = nullptr;
        if (_wfopen_s(&f, (dir + L"\\lhobvr-eye-size.txt").c_str(), L"r") == 0 && f) {
            if (fscanf_s(f, "recommended %u %u", &rw, &rh) != 2) rh = 0;
            fclose(f);
        }
        if (rh < 256 || rh > 8192) rh = 2216;
        const double ss = cfg.GetFloat("vr.supersampling");
        gh = static_cast<unsigned>(rh * ss + 0.5);
        if (gh < 540) gh = 540;
        if (gh > 4320) gh = 4320;
        gw = (narrow ? gh * 4 / 3 : gh * 16 / 9) & ~7u;
        g_lines.push_back("game settings: picture size from SteamVR: " + std::to_string(rh) + " recommended x " +
                          std::to_string(ss).substr(0, 4) + " supersampling = " + std::to_string(gw) + "x" +
                          std::to_string(gh));
    }
    const bool resOn = modOn && gw != 0;
    if (resOn) g_vrW = gw, g_vrH = gh;
    const std::string sw = std::to_string(gw), sh = std::to_string(gh);
    const std::string& thread = cfg.GetString("render.render_thread");
    const std::vector<pcconfig::Override> overrides = {
        {"ScreenWidth", sw, resOn},
        {"ScreenHeight", sh, resOn},
        {"WindowWidth", sw, resOn},
        {"WindowHeight", sh, resOn},
        {"AllowRenderThread", "0", modOn && (thread == "off_in_vr" || thread == "off")},
        {"EdgeAAEnabled", "1", modOn && cfg.GetBool("render.edge_aa")},
        {"DoFEnabled", "0", modOn && cfg.GetBool("render.no_depth_of_field")},
        {"MotionBlurEnabled", "0", modOn && cfg.GetBool("render.no_motion_blur")},
        {"SpeedBlurEnabled", "0", modOn && cfg.GetBool("render.no_speed_blur")},
    };
    const auto changes = pcconfig::Apply(text, overrides, originals);
    if (changes.empty()) {
        if (originals != originalsBefore) WriteAll(origPath, pcconfig::FormatOriginals(originals));
        g_lines.push_back(std::string("game settings: ") + (test ? "test profile's " : "") + "pcconfig.txt already as wanted");
        return;
    }
    const std::wstring backup = path + L".lhobvr-backup";
    if (!Exists(backup)) CopyFileW(path.c_str(), backup.c_str(), TRUE);  // first change ever: keep the untouched file
    if (!WriteAll(path, text)) {
        g_lines.push_back("game settings: could not write pcconfig.txt - nothing changed");
        return;
    }
    WriteAll(origPath, pcconfig::FormatOriginals(originals));
    for (const auto& c : changes) g_lines.push_back(std::string("game settings: ") + (test ? "(test profile) " : "") + c);
}

bool InGame() { return g_inGame; }

void LogResult() {
    for (const auto& l : g_lines) LOG_I("%s", l.c_str());
}

bool VrPictureSize(unsigned& w, unsigned& h) {
    if (!g_vrW) return false;
    w = g_vrW, h = g_vrH;
    return true;
}

}  // namespace lhobvr::game_settings
