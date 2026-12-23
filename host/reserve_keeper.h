#pragma once
// LEGO The Hobbit VR, vr.recover_reserve (BUG-015, host patch 0019).
// SteamVR normally holds one finished picture in reserve. Once lost, it did not
// come back by itself (except after long hold-ups or the SteamVR dashboard), and
// the motion juddered from then on. This decides when the headset program makes
// one short deliberate pause to win the reserve back, checks the result, and
// starts with the pause that worked last time. Pure logic: no clock, no SteamVR.
#include <cstdio>
#include <string>

namespace lhobvr {

struct ReservePause {
    double periods;  // length in headset frames
    bool beforeEnd;  // true: before handing the picture over; false: before waiting for the next frame
};
inline constexpr ReservePause kReservePauses[] = {{1.5, false}, {1.5, true}, {2.5, false}, {2.5, true}, {1.0, true}, {3.2, true}};
inline constexpr int kReservePauseCount = 6;

class ReserveKeeper {
public:
    // Call once per headset frame. Returns true when `out` should be done in the
    // next frame. `note` is set when there is something to log.
    bool Frame(double now, bool reserve, bool focused, bool recover, bool test, ReservePause& out, std::string& note) {
        note.clear();
        if (!focused) {  // dashboard, start: SteamVR refills by itself; start over afterwards
            state_ = State::Idle;
            had_ = false;
            heldSince_ = -1;
            return false;
        }
        if (reserve) {
            if (state_ == State::Checking) {
                char t[120];
                snprintf(t, sizeof(t), "won back by pause %d (%.1f frames %s) after %.1f s", method_,
                         kReservePauses[method_].periods, kReservePauses[method_].beforeEnd ? "before hand-over" : "before wait", now - tried_);
                note = t;
                best_ = method_;
                backoff_ = kBackoff;
            } else if (state_ != State::Idle) {
                note = "came back by itself";
            }
            state_ = State::Idle;
            had_ = true;
            if (heldSince_ < 0) heldSince_ = now;
            if (test && losses_ < kTestLosses && nudges_ < 150 && now - heldSince_ > (losses_ || nudges_ ? kTestHold : kTestStart) && now - nudged_ > 1.0) {
                nudged_ = now;
                ++nudges_;
                provoking_ = true;
                out = {nudges_ % 2 ? 0.9 : 0.6, true};
                note = "test: pause to lose the reserve on purpose";
                return true;
            }
            return false;
        }
        heldSince_ = -1;
        if (!had_ || !recover) return false;
        if (state_ == State::Idle) {
            state_ = State::Waiting;
            next_ = now + kSettle;
            tries_ = 0;
            // the test measures every pause in turn; play starts with the one that worked
            first_ = provoking_ && test ? losses_ % kReservePauseCount : best_;
            if (provoking_) ++losses_;
            provoking_ = false;
        }
        if (state_ == State::Checking && now - tried_ > kCheck) {
            char t[80];
            snprintf(t, sizeof(t), "pause %d did not bring it back", method_);
            note = t;
            state_ = State::Waiting;
            next_ = now + kGap;
            if (++tries_ >= kReservePauseCount) {
                tries_ = 0;
                next_ = now + backoff_;
                note += "; all tried, resting";
                backoff_ = backoff_ < 600 ? backoff_ * 2 : 600;
            }
        }
        if (state_ == State::Waiting && now >= next_) {
            method_ = (first_ + tries_) % kReservePauseCount;
            tried_ = now;
            state_ = State::Checking;
            out = kReservePauses[method_];
            return true;
        }
        return false;
    }
    static constexpr double kSettle = 0.5, kCheck = 1.0, kGap = 1.0, kBackoff = 60, kTestStart = 45, kTestHold = 6;
    static constexpr int kTestLosses = 12;

private:
    enum class State { Idle, Waiting, Checking } state_{State::Idle};
    bool had_{false}, provoking_{false};
    int best_{0}, method_{0}, tries_{0}, first_{0}, losses_{0}, nudges_{0};
    double next_{0}, tried_{0}, nudged_{-10}, heldSince_{-1}, backoff_{kBackoff};
};

}  // namespace lhobvr
