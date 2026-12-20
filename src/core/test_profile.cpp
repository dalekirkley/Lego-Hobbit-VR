#include "core/test_profile.h"

#include <shlobj.h>

#include <cstring>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/fake_cloud.h"
#include "diagnostics/log.h"
#include "schema_gen.h"

namespace lhobvr::test_profile {
namespace {

using GetFolder_t = HRESULT(WINAPI*)(HWND, int, HANDLE, DWORD, LPSTR);
GetFolder_t g_real = nullptr;
std::string g_dir;
const char* g_result = nullptr;
volatile LONG g_calls = 0;
FakeCloud* g_cloud = nullptr;

void* __cdecl MyRemoteStorage() { return g_cloud; }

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

// The exe's import slot for a function, or null.
void** FindImport(HMODULE exe, const char* dll, const char* function) {
    auto* base = reinterpret_cast<unsigned char*>(exe);
    const auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!rva) return nullptr;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + rva); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<char*>(base + d->Name), dll) != 0 || !d->OriginalFirstThunk) continue;
        auto* name = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
        for (; name->u1.AddressOfData; ++name, ++slot) {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) continue;
            const auto* n = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData);
            if (strcmp(n->Name, function) == 0) return reinterpret_cast<void**>(&slot->u1.Function);
        }
    }
    return nullptr;
}

bool Redirect(void** slot, void* to, void** original) {
    DWORD old = 0;
    if (!slot || !VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    if (original) *original = *slot;
    *slot = to;
    VirtualProtect(slot, sizeof(void*), old, &old);
    return true;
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
    g_dir = dir + "\\lhobvr-test-profile";
    CreateDirectoryA(g_dir.c_str(), nullptr);
    g_cloud = new FakeCloud(g_dir + "\\cloud");
    HMODULE exe = GetModuleHandleW(nullptr);
    const bool isGame = GetModuleHandleW(L"steam_api.dll") != nullptr;  // not the tests' stand-in game
    if (!Redirect(FindImport(exe, "SHELL32.dll", "SHGetFolderPathA"), reinterpret_cast<void*>(&MyGetFolder), reinterpret_cast<void**>(&g_real)) ||
        (isGame && !Redirect(FindImport(exe, "steam_api.dll", "SteamRemoteStorage"), reinterpret_cast<void*>(&MyRemoteStorage), nullptr))) {
        // Never go on with the player's real settings or saves in a test run.
        TerminateProcess(GetCurrentProcess(), 0x7E570001);
        return;
    }
    g_result = isGame ? "on (settings folder and Steam cloud saves replaced)" : "on (settings folder replaced)";
}

void LogResult() {
    if (!g_result) return;
    LOG_I("test_profile: %s (folder asked for %ld times so far) %s", g_result, g_calls, g_dir.c_str());
}

}  // namespace lhobvr::test_profile
