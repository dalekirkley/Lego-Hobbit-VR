#pragma once
#include <string>

namespace lhobvr::log {

enum class Level { Error = 0, Warn = 1, Info = 2, Debug = 3 };

void Open(const std::wstring& path);       // truncates; safe to call once
void SetLevel(Level level);
Level ParseLevel(const std::string& name);  // "error|warn|info|debug"
void Write(Level level, const char* fmt, ...);

}  // namespace lhobvr::log

#define LOG_E(...) ::lhobvr::log::Write(::lhobvr::log::Level::Error, __VA_ARGS__)
#define LOG_W(...) ::lhobvr::log::Write(::lhobvr::log::Level::Warn, __VA_ARGS__)
#define LOG_I(...) ::lhobvr::log::Write(::lhobvr::log::Level::Info, __VA_ARGS__)
#define LOG_D(...) ::lhobvr::log::Write(::lhobvr::log::Level::Debug, __VA_ARGS__)
