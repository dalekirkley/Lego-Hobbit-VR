#include "core/pcconfig.h"

#include <sstream>

namespace lhobvr::pcconfig {
namespace {

bool IsSpace(char c) { return c == ' ' || c == '\t'; }

// Finds the line for `key`; returns the offset and length of its value.
bool Find(const std::string& text, const std::string& key, size_t& valStart, size_t& valLen) {
    size_t line = 0;
    while (line < text.size()) {
        size_t end = text.find('\n', line);
        if (end == std::string::npos) end = text.size();
        size_t lineEnd = end;
        if (lineEnd > line && text[lineEnd - 1] == '\r') --lineEnd;
        if (text.compare(line, key.size(), key) == 0 && line + key.size() < lineEnd &&
            IsSpace(text[line + key.size()])) {
            size_t v = line + key.size();
            while (v < lineEnd && IsSpace(text[v])) ++v;
            size_t ve = lineEnd;
            while (ve > v && IsSpace(text[ve - 1])) --ve;
            valStart = v;
            valLen = ve - v;
            return true;
        }
        line = end + 1;
    }
    return false;
}

}  // namespace

bool Get(const std::string& text, const std::string& key, std::string& value) {
    size_t s = 0, n = 0;
    if (!Find(text, key, s, n)) return false;
    value = text.substr(s, n);
    return true;
}

bool Set(std::string& text, const std::string& key, const std::string& value) {
    size_t s = 0, n = 0;
    if (!Find(text, key, s, n)) return false;
    text.replace(s, n, value);
    return true;
}

std::vector<std::string> Apply(std::string& text, const std::vector<Override>& overrides,
                               std::map<std::string, std::string>& originals) {
    std::vector<std::string> changes;
    for (const auto& o : overrides) {
        std::string cur;
        if (!Get(text, o.key, cur)) continue;
        const auto orig = originals.find(o.key);
        if (o.on) {
            if (cur == o.wanted) continue;
            if (orig == originals.end()) originals[o.key] = cur;
            Set(text, o.key, o.wanted);
            changes.push_back(o.key + " " + cur + " -> " + o.wanted);
        } else if (orig != originals.end()) {
            if (cur != orig->second) {
                Set(text, o.key, orig->second);
                changes.push_back(o.key + " " + cur + " -> " + orig->second + " (your own value, restored)");
            }
            originals.erase(orig);
        }
    }
    return changes;
}

std::map<std::string, std::string> ParseOriginals(const std::string& text) {
    std::map<std::string, std::string> out;
    std::istringstream in(text);
    std::string key, value;
    while (in >> key >> value) out[key] = value;
    return out;
}

std::string FormatOriginals(const std::map<std::string, std::string>& originals) {
    std::string out;
    for (const auto& [k, v] : originals) out += k + " " + v + "\r\n";
    return out;
}

}  // namespace lhobvr::pcconfig
