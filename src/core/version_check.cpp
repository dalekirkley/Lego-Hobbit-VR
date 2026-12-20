#include "core/version_check.h"

#include <windows.h>
#include <bcrypt.h>

#include <vector>

namespace lhobvr {
namespace {

std::string Hex(const unsigned char* p, size_t n) {
    static const char* d = "0123456789ABCDEF";
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) {
        s.push_back(d[p[i] >> 4]);
        s.push_back(d[p[i] & 15]);
    }
    return s;
}

class Hasher {
public:
    Hasher() {
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return;
        if (BCryptCreateHash(alg_, &hash_, nullptr, 0, nullptr, 0, 0) < 0) hash_ = nullptr;
    }
    ~Hasher() {
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }
    bool ok() const { return hash_ != nullptr; }
    void Add(const void* p, size_t n) {
        BCryptHashData(hash_, static_cast<PUCHAR>(const_cast<void*>(p)), static_cast<ULONG>(n), 0);
    }
    std::string Finish() {
        unsigned char out[32];
        if (BCryptFinishHash(hash_, out, sizeof(out), 0) < 0) return {};
        return Hex(out, sizeof(out));
    }

private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
};

}  // namespace

std::string Sha256Bytes(const void* data, size_t size) {
    Hasher h;
    if (!h.ok()) return {};
    h.Add(data, size);
    return h.Finish();
}

std::string Sha256File(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    Hasher h;
    std::string result;
    if (h.ok()) {
        std::vector<unsigned char> buf(1 << 20);
        DWORD got = 0;
        bool good = true;
        while ((good = ReadFile(f, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr) != 0) && got)
            h.Add(buf.data(), got);
        if (good) result = h.Finish();
    }
    CloseHandle(f);
    return result;
}

const KnownBuild* FindKnownBuild(const std::string& sha) {
    for (const auto& b : kKnownBuilds)
        if (sha == b.sha256) return &b;
    return nullptr;
}

}  // namespace lhobvr
