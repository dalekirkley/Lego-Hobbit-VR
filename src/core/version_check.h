#pragma once
#include <string>

namespace lhobvr {

// SHA-256 of a file as uppercase hex, or empty on failure.
std::string Sha256File(const std::wstring& path);
// SHA-256 of a buffer as uppercase hex.
std::string Sha256Bytes(const void* data, size_t size);

struct KnownBuild {
    const char* sha256;
    const char* name;
};

// Game builds the mod's hooks were made for. Add a line when a new build is verified.
inline constexpr KnownBuild kKnownBuilds[] = {
    {"072E25E2C0BE8619D92ACD4AE14319164D2EE1CDB1425A295EC2E0F6E2F5C998",
     "LEGO The Hobbit, Steam app 285160 buildid 475949 (exe 1.0.0.29933950)"},
};

const KnownBuild* FindKnownBuild(const std::string& sha256);

}  // namespace lhobvr
