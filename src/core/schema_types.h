#pragma once

namespace lhobvr {

enum class SettingType { Bool, Int, Float, Enum };

struct SettingDef {
    const char* key;
    SettingType type;
    const char* defaultValue;  // text form, as it would appear in lhobvr.ini
    double min;                // Int/Float only
    double max;                // Int/Float only
    const char* enumValues;    // Enum only: "a|b|c"
};

}  // namespace lhobvr
