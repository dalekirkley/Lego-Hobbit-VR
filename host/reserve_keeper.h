#pragma once
// LEGO The Hobbit VR, vr.recover_reserve (BUG-015, host patches 0019 and 0021).
// SteamVR normally holds one finished picture in reserve. A single late picture
// can cost it, and it does not come back by itself: motion judders from then on.
// Measured without the game (tools/reserve_test, 2026-12-22): pauses up to 0.7 s
// never bring it back; sending nothing for 0.85 s or more did, 8 times of 8.
// So: a short black blink. This decides when. Pure logic: no clock, no SteamVR.
#include <cstdio>
#include <string>

namespace lhobvr {

struct ReservePause {
    double seconds;   // > 0: black picture, then send nothing for this long
    double nudge;     // > 0: test only, one late picture (headset frames)
};
inline constexpr double kBlinkSeconds[] = {1.0, 1.5, 2.2};
inline constexpr int kBlinkCount = 3;

class ReserveKeeper {
public:
    // Call once per headset frame. Returns true when `out` should be done next.
    // `note` is set when there is something to log.
    bool Frame(double now, bool reserve, bool focused, bool recover, bool test, ReservePause& out, std::string& note) {
        note.clear();
        const bool checking = state_ == State::Checking;
        if (!focused && !(checking && now < checkAt_)) {  // dashboard, start: SteamVR refills by itself
            state_ = State::Idle;
            had_ = false;
            heldSince_ = -1;
            return false;
        }
        if (reserve) {
            if (checking) {
                char t[96];
                snprintf(t, sizeof(t), "won back by a blink of %.1f s, %.1f s after the loss", kBlinkSeconds[try_], now - lostAt_);
                note = t;
                quietUntil_ = now + kSpacing;
            } else if (state_ != State::Idle) {
                note = "came back by itself";
            }
            state_ = State::Idle;
            had_ = true;
            if (heldSince_ < 0) heldSince_ = now;
            if (test && nudges_ < kTestNudges && now - heldSince_ > kTestStart && now - nudged_ > 1.0) {
                nudged_ = now;
                ++nudges_;
                out = {0, nudges_ % 2 ? 0.9 : 0.6};
                return true;
            }
            return false;
        }
        heldSince_ = -1;
        if (!had_ || !recover) return false;
        if (state_ == State::Idle) {
            state_ = State::Waiting;
            lostAt_ = now;
            next_ = now + kSettle > quietUntil_ ? now + kSettle : quietUntil_;  // never blink after blink
            try_ = 0;
        }
        if (checking) {
            if (now < checkAt_) return false;
            char t[80];
            snprintf(t, sizeof(t), "a blink of %.1f s did not bring it back", kBlinkSeconds[try_]);
            note = t;
            state_ = State::Waiting;
            next_ = now + kSpacing;
            if (++try_ >= kBlinkCount) {
                note += "; giving up until it was held again";
                had_ = false;
                state_ = State::Idle;
            }
            return false;
        }
        if (state_ == State::Waiting && now >= next_) {
            state_ = State::Checking;
            checkAt_ = now + kBlinkSeconds[try_] + kCheck;
            out = {kBlinkSeconds[try_], 0};
            return true;
        }
        return false;
    }
    static constexpr double kSettle = 1.0, kCheck = 2.0, kSpacing = 60, kTestStart = 30;
    static constexpr int kTestNudges = 150;

private:
    enum class State { Idle, Waiting, Checking } state_{State::Idle};
    bool had_{false};
    int try_{0}, nudges_{0};
    double next_{0}, checkAt_{0}, lostAt_{0}, quietUntil_{-1}, nudged_{-10}, heldSince_{-1};
};

}  // namespace lhobvr
