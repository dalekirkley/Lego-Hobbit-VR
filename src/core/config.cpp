#include "core/config.h"

#include <cctype>
#include <cstdlib>
#include <sstream>

namespace lhobvr {
namespace {

std::string Trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::string Lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const SettingDef* Find(const SettingDef* schema, size_t n, const std::string& key) {
    for (size_t i = 0; i < n; ++i)
        if (key == schema[i].key) return &schema[i];
    return nullptr;
}

bool ParseNumber(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end && *end == '\0';
}

// Returns normalised value text, or empty string + reason if invalid.
std::string Validate(const SettingDef& d, const std::string& raw, std::string& why) {
    switch (d.type) {
    case SettingType::Bool: {
        const std::string v = Lower(raw);
        if (v == "true" || v == "1" || v == "on" || v == "yes") return "true";
        if (v == "false" || v == "0" || v == "off" || v == "no") return "false";
        why = "expected true/false";
        return {};
    }
    case SettingType::Int:
    case SettingType::Float: {
        double x = 0;
        if (!ParseNumber(raw, x)) { why = "not a number"; return {}; }
        if (d.type == SettingType::Int && x != static_cast<long long>(x)) {
            why = "expected a whole number";
            return {};
        }
        if (x < d.min || x > d.max) {
            std::ostringstream o;
            o << "out of range [" << d.min << ", " << d.max << "]";
            why = o.str();
            return {};
        }
        return raw;
    }
    case SettingType::Enum: {
        const std::string v = Lower(raw);
        std::string all = d.enumValues;
        size_t start = 0;
        while (start <= all.size()) {
            size_t bar = all.find('|', start);
            if (bar == std::string::npos) bar = all.size();
            if (all.substr(start, bar - start) == v) return v;
            start = bar + 1;
        }
        why = std::string("expected one of ") + d.enumValues;
        return {};
    }
    }
    why = "unknown type";
    return {};
}

}  // namespace

Config Config::Defaults(const SettingDef* schema, size_t n) {
    Config c;
    for (size_t i = 0; i < n; ++i) c.values_[schema[i].key] = schema[i].defaultValue;
    return c;
}

Config Config::Parse(const std::string& text, const SettingDef* schema, size_t n,
                     std::vector<std::string>& warnings) {
    Config c = Defaults(schema, n);
    std::istringstream in(text);
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        if (lineNo == 1 && line.size() >= 3 &&
            static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF)
            line = line.substr(3);  // UTF-8 BOM (Notepad adds one)
        const size_t hash = line.find_first_of("#;");
        if (hash != std::string::npos) line = line.substr(0, hash);
        line = Trim(line);
        if (line.empty() || line[0] == '[') continue;  // blank or [section]
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            warnings.push_back("line " + std::to_string(lineNo) + ": no '=' - ignored");
            continue;
        }
        const std::string key = Lower(Trim(line.substr(0, eq)));
        const std::string raw = Trim(line.substr(eq + 1));
        const SettingDef* d = Find(schema, n, key);
        if (!d) {
            warnings.push_back("line " + std::to_string(lineNo) + ": unknown setting '" + key + "' - ignored");
            continue;
        }
        std::string why;
        const std::string v = Validate(*d, raw, why);
        if (v.empty()) {
            warnings.push_back("line " + std::to_string(lineNo) + ": " + key + " = '" + raw + "' " + why +
                               " - using default " + d->defaultValue);
            continue;
        }
        c.values_[key] = v;
    }
    return c;
}

std::string Config::SetInIniText(const std::string& text, const std::string& key, const std::string& value) {
    size_t line = 0;
    while (line < text.size()) {
        size_t end = text.find('\n', line);
        if (end == std::string::npos) end = text.size();
        size_t k = line;
        while (k < end && (text[k] == ' ' || text[k] == '\t')) ++k;
        if (text.compare(k, key.size(), key) == 0) {
            size_t a = k + key.size();
            while (a < end && (text[a] == ' ' || text[a] == '\t')) ++a;
            if (a < end && text[a] == '=') {
                size_t lineEnd = end;
                if (lineEnd > line && text[lineEnd - 1] == '\r') --lineEnd;
                return text.substr(0, line) + key + " = " + value + text.substr(lineEnd);
            }
        }
        line = end + 1;
    }
    std::string out = text;
    if (!out.empty() && out.back() != '\n') out += "\n";
    return out + key + " = " + value + "\n";
}

std::string Config::DefaultIniText(const SettingDef* schema, size_t n) {
    std::ostringstream o;
    o << "# LEGO The Hobbit VR settings. Edit and save - changes apply while the game runs.\n"
         "# Bad values are ignored (logged in lhobvr.log) and the default is used.\n\n";
    for (size_t i = 0; i < n; ++i) o << schema[i].key << " = " << schema[i].defaultValue << "\n";
    return o.str();
}

bool Config::GetBool(const char* key) const { return GetString(key) == "true"; }
double Config::GetFloat(const char* key) const { return std::strtod(GetString(key).c_str(), nullptr); }
int Config::GetInt(const char* key) const { return static_cast<int>(GetFloat(key)); }

const std::string& Config::GetString(const char* key) const {
    static const std::string empty;
    auto it = values_.find(key);
    return it == values_.end() ? empty : it->second;
}

}  // namespace lhobvr
