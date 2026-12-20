#pragma once
// dev.test_profile: test runs use their own settings + saves folder
// (<game folder>\lhobvr-test-profile), so they can never change the player's.
// The game asks Windows for the per-user folder with SHGetFolderPathA; we
// answer that one question differently, in this process only.
#include <windows.h>

namespace lhobvr::test_profile {

void ApplyEarly(HMODULE self);  // from DllMain, before the game's own code runs
void LogResult();               // once the log is open

}  // namespace lhobvr::test_profile
