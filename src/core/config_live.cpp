// Live config: load lhobvr.ini, validate, and hot-reload when the file changes.
#include <windows.h>

#include <atomic>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#include "core/config.h"
#include "diagnostics/log.h"
#include "schema_gen.h"

namespace lhobvr::live_config {
namespace {

std::mutex g_mutex;
std::mutex g_saveMutex;
std::shared_ptr<const Config> g_current;
std::wstring g_path;
std::atomic<bool> g_stop{false};
constexpr size_t kSchemaCount = sizeof(kSchema) / sizeof(kSchema[0]);

bool ReadFileText(const std::wstring& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

FILETIME WriteTime(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return FILETIME{};
    return a.ftLastWriteTime;
}

void Load(bool initial) {
    std::string text;
    std::vector<std::string> warnings;
    Config next;
    if (!ReadFileText(g_path, text)) {
        if (initial) {
            LOG_I("config: lhobvr.ini not found - writing defaults");
            std::ofstream(g_path, std::ios::binary) << Config::DefaultIniText(kSchema, kSchemaCount);
        }
        next = Config::Defaults(kSchema, kSchemaCount);
    } else {
        next = Config::Parse(text, kSchema, kSchemaCount, warnings);
    }
    for (const auto& w : warnings) LOG_W("config: %s", w.c_str());
    log::SetLevel(log::ParseLevel(next.GetString("diagnostics.log_level")));

    auto snap = std::make_shared<const Config>(std::move(next));
    std::shared_ptr<const Config> prev;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        prev = g_current;
        g_current = snap;
    }
    if (initial || !prev) {
        for (const auto& [k, v] : snap->All()) LOG_I("config: %s = %s", k.c_str(), v.c_str());
    } else {
        int changed = 0;
        for (const auto& [k, v] : snap->All()) {
            const std::string& old = prev->GetString(k.c_str());
            if (old != v) {
                LOG_I("config: hot-reload %s: %s -> %s", k.c_str(), old.c_str(), v.c_str());
                ++changed;
            }
        }
        if (!changed) LOG_D("config: file saved, no setting changed");
    }
}

}  // namespace

void Start(const std::wstring& iniPath) {
    g_path = iniPath;
    Load(true);
    // Detached on purpose: a joinable std::thread still alive at process exit
    // calls std::terminate (crash on quit). The thread only sleeps and polls.
    std::thread([] {
        FILETIME last = WriteTime(g_path);
        while (!g_stop) {
            Sleep(500);
            const FILETIME now = WriteTime(g_path);
            if (CompareFileTime(&now, &last) != 0) {
                last = now;
                Sleep(100);  // let the editor finish writing
                std::lock_guard<std::mutex> lock(g_saveMutex);  // never read a half-written Save
                Load(false);
            }
        }
    }).detach();
}

std::shared_ptr<const Config> Get() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_current) g_current = std::make_shared<const Config>(Config::Defaults(kSchema, kSchemaCount));
    return g_current;
}

bool Save(const std::vector<std::pair<std::string, std::string>>& values) {
    std::lock_guard<std::mutex> lock(g_saveMutex);
    std::string text;
    if (!ReadFileText(g_path, text)) text = Config::DefaultIniText(kSchema, kSchemaCount);
    for (const auto& [k, v] : values) text = Config::SetInIniText(text, k, v);
    {
        std::ofstream f(g_path, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f << text;
        f.flush();
        if (!f) return false;
    }
    Load(false);  // Get() has the new values at once, not at the next file check
    return true;
}

bool ResetToDefaults(const std::vector<std::string>& keys) {
    const Config def = Config::Defaults(kSchema, kSchemaCount);
    std::vector<std::pair<std::string, std::string>> values;
    for (const auto& k : keys) values.emplace_back(k, def.GetString(k.c_str()));
    return Save(values);
}

void Stop() { g_stop = true; }

}  // namespace lhobvr::live_config
