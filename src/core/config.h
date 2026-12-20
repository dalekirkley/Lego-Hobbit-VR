#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/schema_types.h"

namespace lhobvr {

// A validated snapshot of every setting. Always complete: any key missing from
// the ini, or with a bad value, holds its schema default.
class Config {
public:
    bool GetBool(const char* key) const;
    double GetFloat(const char* key) const;
    int GetInt(const char* key) const;
    const std::string& GetString(const char* key) const;  // enums + raw text
    const std::map<std::string, std::string>& All() const { return values_; }

    // Parse ini text ("key = value", '#' or ';' comments) and validate against
    // the schema table. Problems go into `warnings`; never throws.
    static Config Parse(const std::string& text, const SettingDef* schema,
                        size_t schemaCount, std::vector<std::string>& warnings);
    static Config Defaults(const SettingDef* schema, size_t schemaCount);

    // Set `key = value` in ini text: replaces the first line for that key
    // (keeping its comments-free form) or appends a line. Pure, unit-tested.
    static std::string SetInIniText(const std::string& text, const std::string& key, const std::string& value);

    // Text of an ini file holding every setting at its default, with labels.
    static std::string DefaultIniText(const SettingDef* schema, size_t schemaCount);

private:
    std::map<std::string, std::string> values_;
};

// Live config for the mod: loads lhobvr.ini next to our DLL, watches it for
// changes (hot reload) and logs what changed.
namespace live_config {
void Start(const std::wstring& iniPath);   // loads once, then watches
std::shared_ptr<const Config> Get();       // current snapshot (never null after Start)
// Save settings into lhobvr.ini and use them at once. Returns false if the
// file could not be written.
bool Save(const std::vector<std::pair<std::string, std::string>>& values);
// Save the schema defaults for these settings.
bool ResetToDefaults(const std::vector<std::string>& keys);
void Stop();
}  // namespace live_config

}  // namespace lhobvr
