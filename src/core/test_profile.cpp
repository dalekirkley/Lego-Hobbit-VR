#include "core/test_profile.h"

#include <shlobj.h>

#include <cstring>
#include <string>
#include <vector>

#include "core/config.h"
#include "diagnostics/log.h"
#include "schema_gen.h"

namespace lhobvr::test_profile {
namespace {

using GetFolder_t = HRESULT(WINAPI*)(HWND, int, HANDLE, DWORD, LPSTR);
GetFolder_t g_real = nullptr;
std::string g_dir;
const char* g_result = nullptr;
volatile LONG g_calls = 0;

HRESULT WINAPI MyGetFolder(HWND wnd, int csidl, HANDLE token, DWORD flags, LPSTR path) {
    const int id = csidl & 0xFF;  // the rest are flags
    if (path && (id == CSIDL_APPDATA || id == CSIDL_LOCAL_APPDATA || id == CSIDL_PERSONAL)) {
        InterlockedIncrement(&g_calls);
        strcpy_s(path, MAX_PATH, g_dir.c_str());
        return S_OK;
    }
    return g_real(wnd, csidl, token, flags, path);
}

std::string ReadText(const std::string& path) {
    HANDLE f = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    std::string s(64 * 1024, '\0');
    DWORD got = 0;
    if (!ReadFile(f, s.data(), static_cast<DWORD>(s.size()), &got, nullptr)) got = 0;
    CloseHandle(f);
    s.resize(got);
    return s;
}

// The exe's import slot for SHELL32!SHGetFolderPathA, or null.
void** FindImport(HMODULE exe) {
    auto* base = reinterpret_cast<unsigned char*>(exe);
    const auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!rva) return nullptr;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + rva); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<char*>(base + d->Name), "SHELL32.dll") != 0 || !d->OriginalFirstThunk) continue;
        auto* name = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
        for (; name->u1.AddressOfData; ++name, ++slot) {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) continue;
            const auto* n = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData);
            if (strcmp(n->Name, "SHGetFolderPathA") == 0) return reinterpret_cast<void**>(&slot->u1.Function);
        }
    }
    return nullptr;
}

}  // namespace

void ApplyEarly(HMODULE self) {
    char buf[MAX_PATH] = {};
    if (!GetModuleFileNameA(self, buf, MAX_PATH)) return;
    std::string dir(buf);
    dir.resize(dir.find_last_of("\\/"));
    std::vector<std::string> warnings;
    const Config cfg = Config::Parse(ReadText(dir + "\\lhobvr.ini"), kSchema, sizeof(kSchema) / sizeof(kSchema[0]), warnings);
    if (!cfg.GetBool("dev.test_profile")) return;
    void** slot = FindImport(GetModuleHandleW(nullptr));
    if (!slot) {
        g_result = "FAILED - import not found, the game uses the player's own folder";
        return;
    }
    g_dir = dir + "\\lhobvr-test-profile";
    CreateDirectoryA(g_dir.c_str(), nullptr);
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
        g_result = "FAILED - could not change the import, the game uses the player's own folder";
        return;
    }
    g_real = reinterpret_cast<GetFolder_t>(*slot);
    *slot = reinterpret_cast<void*>(&MyGetFolder);
    VirtualProtect(slot, sizeof(void*), old, &old);
    g_result = "on";
}

void LogResult() {
    if (!g_result) return;
    LOG_I("test_profile: %s (folder asked for %ld times so far) %s", g_result, g_calls, g_dir.c_str());
}

}  // namespace lhobvr::test_profile
