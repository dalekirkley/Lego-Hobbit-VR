#pragma once
// dev.test_profile: test runs use their own settings + saves folder
// (<game folder>\lhobvr-test-profile), so they can never change the player's.
// The game asks Windows for the per-user folder (SHGetFolderPathA) and keeps
// its saves in Steam's cloud storage (SteamRemoteStorage). In this process only,
// the first gets another answer and the second is replaced (core/fake_cloud.h).
// If either cannot be done, the process ends: it never falls back to the
// player's own files.
#include <windows.h>

namespace lhobvr::test_profile {

void ApplyEarly(HMODULE self);  // from DllMain, before the game's own code runs
void LogResult();               // once the log is open

}  // namespace lhobvr::test_profile
