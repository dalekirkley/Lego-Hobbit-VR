#pragma once
// Pure text helpers for the game's own settings file, pcconfig.txt
// ("Key<spaces>Value" per line, CRLF). No file access here, so the unit
// tests can check every case.
#include <map>
#include <string>
#include <vector>

namespace lhobvr::pcconfig {

// Value of `key`, or false if the file has no such line.
bool Get(const std::string& text, const std::string& key, std::string& value);

// Replace the value of `key`, keeping the key's padding and the line ending.
// Returns false (text unchanged) if the key is missing.
bool Set(std::string& text, const std::string& key, const std::string& value);

// One setting the mod wants while a flag is on.
struct Override {
    std::string key;     // e.g. "DoFEnabled"
    std::string wanted;  // value while the flag is on, e.g. "0"
    bool on;             // the mod's flag
};

// Apply `overrides` to `text`. `originals` holds the player's own values for
// keys the mod changed earlier ("key -> value"): it gains an entry when the mod
// first changes a key, and loses it when a flag is turned off and the player's
// value is put back. Returns one log line per change (empty: nothing to do).
std::vector<std::string> Apply(std::string& text, const std::vector<Override>& overrides,
                               std::map<std::string, std::string>& originals);

// The originals file: "key value" per line.
std::map<std::string, std::string> ParseOriginals(const std::string& text);
std::string FormatOriginals(const std::map<std::string, std::string>& originals);

}  // namespace lhobvr::pcconfig
