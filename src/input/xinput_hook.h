#pragma once
// Gamepad hook (xinput1_3). Stage 1: developer button injection only.
// Stage 3 will feed the Steam Frame controllers through the same hook.
#include <cstdint>
#include <string>

namespace lhobvr::xinput_hook {

bool Install();                 // only when dev.input_inject is on (needs game restart)
bool Installed();
uint16_t Buttons();
bool PollIfIdle();              // read pad 0 ourselves if the game has not for 100 ms (cutscenes)             // the buttons the game last saw on pad 0
// Queue a script (see input/press_script.h). Replaces any running script.
bool Run(const std::string& script, std::string& error);
bool Busy();                    // a script is still playing
void OnPresent();               // polls the `lhobvr_press` trigger file
unsigned PollsLastSecond();     // how often the game asks for pad state

}  // namespace lhobvr::xinput_hook
