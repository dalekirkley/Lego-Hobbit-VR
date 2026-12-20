#include "core/fake_cloud.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace lhobvr {
namespace {
std::vector<fs::path> Files(const std::string& dir) {
    std::vector<fs::path> v;
    std::error_code e;
    for (fs::recursive_directory_iterator it(dir, e), end; !e && it != end; it.increment(e))
        if (it->is_regular_file(e)) v.push_back(it->path());
    std::sort(v.begin(), v.end());
    return v;
}
}  // namespace

std::string FakeCloud::Path(const char* name) const {
    if (!name || !*name) return {};
    std::string n(name);
    for (char& c : n) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (n[0] == '/' || n.find("..") != std::string::npos || n.find(':') != std::string::npos) return {};
    return dir_ + "/" + n;
}

bool FakeCloud::FileWrite(const char* name, const void* data, int32_t size) {
    const std::string p = Path(name);
    if (p.empty() || size < 0) return false;
    std::error_code e;
    fs::create_directories(fs::path(p).parent_path(), e);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(static_cast<const char*>(data), size);
    return f.good();
}

int32_t FakeCloud::FileRead(const char* name, void* data, int32_t size) {
    const std::string p = Path(name);
    if (p.empty() || size < 0) return 0;
    std::ifstream f(p, std::ios::binary);
    if (!f) return 0;
    f.read(static_cast<char*>(data), size);
    return static_cast<int32_t>(f.gcount());
}

bool FakeCloud::FileForget(const char* name) { return FileExists(name); }

bool FakeCloud::FileDelete(const char* name) {
    const std::string p = Path(name);
    std::error_code e;
    return !p.empty() && fs::remove(p, e);
}

bool FakeCloud::FileExists(const char* name) {
    const std::string p = Path(name);
    std::error_code e;
    return !p.empty() && fs::is_regular_file(p, e);
}

int32_t FakeCloud::GetFileSize(const char* name) {
    if (!FileExists(name)) return 0;
    std::error_code e;
    return static_cast<int32_t>(fs::file_size(Path(name), e));
}

int64_t FakeCloud::GetFileTimestamp(const char* name) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!FileExists(name) || !GetFileAttributesExA(Path(name).c_str(), GetFileExInfoStandard, &a)) return 0;
    const uint64_t t = (static_cast<uint64_t>(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
    return static_cast<int64_t>(t / 10000000ULL - 11644473600ULL);  // Windows time -> seconds since 1970
}

int32_t FakeCloud::GetFileCount() { return static_cast<int32_t>(Files(dir_).size()); }

const char* FakeCloud::GetFileNameAndSize(int index, int32_t* size) {
    const auto files = Files(dir_);
    if (size) *size = 0;
    lastName_.clear();
    if (index < 0 || index >= static_cast<int>(files.size())) return lastName_.c_str();
    std::error_code e;
    lastName_ = fs::relative(files[index], dir_, e).generic_string();
    if (size) *size = static_cast<int32_t>(fs::file_size(files[index], e));
    return lastName_.c_str();
}

bool FakeCloud::GetQuota(int32_t* total, int32_t* available) {
    if (total) *total = 100 * 1024 * 1024;
    if (available) *available = 90 * 1024 * 1024;
    return true;
}

// The caller's stack layout is unknown here, so returning is not safe.
#define STOP(n) void FakeCloud::Stop##n() { \
    OutputDebugStringA("lhobvr: unexpected Steam cloud call " #n ", ending the test run\n"); \
    TerminateProcess(GetCurrentProcess(), 0xC10D0000u + n); }
STOP(17) STOP(18) STOP(19) STOP(20) STOP(21) STOP(22) STOP(23) STOP(24) STOP(25) STOP(26)
STOP(27) STOP(28) STOP(29) STOP(30) STOP(31) STOP(32) STOP(33) STOP(34) STOP(35) STOP(36)
#undef STOP

}  // namespace lhobvr
