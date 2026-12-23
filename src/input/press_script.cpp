#include "input/press_script.h"

#include <cctype>
#include <cstdlib>

namespace lhobvr::press {

uint32_t ButtonMask(const std::string& n) {
    struct B { const char* name; uint32_t mask; };
    static const B kButtons[] = {
        {"up", 0x0001},   {"down", 0x0002}, {"left", 0x0004}, {"right", 0x0008}, {"start", 0x0010},
        {"back", 0x0020}, {"ls", 0x0040},   {"rs", 0x0080},   {"lb", 0x0100},    {"rb", 0x0200},
        {"a", 0x1000},    {"b", 0x2000},    {"x", 0x4000},    {"y", 0x8000},
        {"lup", kStickUp}, {"ldown", kStickDown}, {"lleft", kStickLeft}, {"lright", kStickRight},
    };
    for (const B& b : kButtons)
        if (n == b.name) return b.mask;
    return 0;
}

bool Parse(const std::string& text, std::vector<Step>& out, std::string& error) {
    out.clear();
    std::string tok;
    auto flush = [&]() -> bool {
        if (tok.empty()) return true;
        std::string name = tok, dur;
        tok.clear();
        const size_t colon = name.find(':');
        if (colon != std::string::npos) {
            dur = name.substr(colon + 1);
            name = name.substr(0, colon);
        }
        uint32_t ms = kDefaultHoldMs;
        std::string& last = dur.empty() ? name : dur;
        const bool joined = !last.empty() && last.back() == '~';
        if (joined) last.pop_back();
        if (!dur.empty()) {
            char* end = nullptr;
            const unsigned long v = std::strtoul(dur.c_str(), &end, 10);
            if (*end != '\0' || v > 600000) {
                error = "bad duration in '" + name + ":" + dur + "'";
                return false;
            }
            ms = static_cast<uint32_t>(v);
        }
        if (name == "wait") {
            if (dur.empty()) { error = "wait needs a duration, e.g. wait:1000"; return false; }
            out.push_back({0, ms});
            return true;
        }
        uint32_t mask = 0;
        size_t start = 0;
        while (start <= name.size()) {
            const size_t plus = name.find('+', start);
            const std::string part = name.substr(start, plus == std::string::npos ? std::string::npos : plus - start);
            const uint32_t m = ButtonMask(part);
            if (!m) { error = "unknown button '" + part + "'"; return false; }
            mask |= m;
            if (plus == std::string::npos) break;
            start = plus + 1;
        }
        out.push_back({mask, ms});
        if (!joined) out.push_back({0, kGapMs});
        return true;
    };
    for (char c : text) {
        if (c == ' ' || c == ',' || c == ';' || c == '\n' || c == '\r' || c == '\t') {
            if (!flush()) return false;
        } else {
            tok.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return flush();
}

uint32_t TotalMs(const std::vector<Step>& steps) {
    uint32_t t = 0;
    for (const Step& s : steps) t += s.ms;
    return t;
}

uint32_t ButtonsAt(const std::vector<Step>& steps, uint32_t elapsedMs) {
    uint32_t t = 0;
    for (const Step& s : steps) {
        if (elapsedMs < t + s.ms) return s.buttons;
        t += s.ms;
    }
    return 0;
}

}  // namespace lhobvr::press
