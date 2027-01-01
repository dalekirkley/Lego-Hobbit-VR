// Names and registers from a Direct3D 9 shader's constant table ("CTAB"). Pure logic, unit tested.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace lhobvr::shader_names {

struct Entry {
    std::string name;
    int set = 0;  // 0 bool, 1 int4, 2 float4, 3 sampler
    int reg = 0, count = 0;
};

// Empty when the shader carries no table.
inline std::vector<Entry> Read(const uint32_t* code, size_t maxTokens = 65536) {
    std::vector<Entry> out;
    for (size_t i = 1; i < maxTokens && code[i] != 0x0000FFFF;) {
        if ((code[i] & 0xFFFF) != 0xFFFE) {
            i += 1 + ((code[i] >> 24) & 0x0F);
            continue;
        }
        const size_t len = (code[i] >> 16) & 0x7FFF;
        if (len >= 8 && i + len < maxTokens && code[i + 1] == 0x42415443) {  // "CTAB"
            const char* base = reinterpret_cast<const char*>(code + i + 2);
            const size_t bytes = (len - 1) * 4;
            uint32_t head[7];
            std::memcpy(head, base, sizeof(head));
            const size_t n = head[3], at = head[4];
            for (size_t k = 0; k < n && n < 1024 && at + (k + 1) * 20 <= bytes; ++k) {
                uint32_t name = 0;
                uint16_t v[3] = {};
                std::memcpy(&name, base + at + k * 20, 4);
                std::memcpy(v, base + at + k * 20 + 4, 6);
                if (name >= bytes) continue;
                Entry e;
                for (size_t c = name; c < bytes && base[c]; ++c) e.name += base[c];
                e.set = v[0], e.reg = v[1], e.count = v[2];
                out.push_back(e);
            }
            return out;
        }
        i += 1 + len;
    }
    return out;
}

inline int SamplerOf(const std::vector<Entry>& all, const char* name) {
    for (const Entry& e : all)
        if (e.set == 3 && e.name == name) return e.reg;
    return -1;
}

}  // namespace lhobvr::shader_names
