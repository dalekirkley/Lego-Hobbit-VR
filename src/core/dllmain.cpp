// DllMain does almost nothing on purpose: Windows holds a global lock here
// (the "loader lock"), so all real start-up happens on the game's first call
// to Direct3DCreate9 (see entry.cpp). The one exception is the test profile,
// which must be in place before the game looks up its settings folder; it only
// reads lhobvr.ini and changes one pointer.
#include <windows.h>

#include "core/entry.h"
#include "core/game_settings.h"
#include "core/test_profile.h"

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        lhobvr::entry::SetModule(module);
        lhobvr::test_profile::ApplyEarly(module);
        lhobvr::game_settings::ApplyEarly(module);  // VR values in pcconfig.txt before the game reads it
    } else if (reason == DLL_PROCESS_DETACH && reserved == nullptr) {
        lhobvr::entry::Shutdown();  // FreeLibrary only; skip on process exit
    }
    return TRUE;
}
