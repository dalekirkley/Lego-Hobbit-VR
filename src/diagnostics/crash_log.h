#pragma once
// diagnostics.crash_log: on a crash, log the exception, registers and a rough
// call stack, and write a minidump to lhobvr-logs\ (then Windows carries on).
namespace lhobvr::crash_log {
void Install();  // at start, and again once the device exists (in case the game set its own filter)
}  // namespace lhobvr::crash_log
