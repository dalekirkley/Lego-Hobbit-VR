// vr.max_fps (patch 0025): show every 3D pair equally long, for example two refreshes
// of a 120 Hz headset for 60 pairs a second. Pure logic, unit tested.
#pragma once
#include <cmath>
#include <cstdint>

namespace lhobvr {

class PairPace {
public:
    // The refresh period SteamVR names. It may name a multiple while it holds a slow
    // program back: that is not a new refresh rate (the lowest the headset has is 72).
    void NotePeriod(double us) {
        if (us < 3000.0 || us > 100000.0) return;
        const double times = us / period_;
        if (period_ > 0.0 && times > 1.9 && std::fabs(times - std::round(times)) < 0.05) return;
        period_ = us;
    }
    int RefreshesPerPair(int maxFps) const {
        if (maxFps <= 0 || period_ <= 0.0) return 1;
        const int n = static_cast<int>(1e6 / period_ / maxFps + 0.34);
        return n < 1 ? 1 : n;
    }
    double PeriodUs() const { return period_; }

private:
    double period_ = 0.0;
};

// When to ask SteamVR for the next frame so that it is the one n refreshes further on
// (patch 0028). Asked late, xrWaitFrame does not wait for the next refresh but answers at
// once, for the first refresh that can still be made. Holding back 1.5 refreshes from the
// last answer therefore gave one and two in turns. So: calls on a fixed beat of n refreshes,
// always at the same place between two refreshes: a little after the moment SteamVR answers
// at when it is asked every refresh. Which refresh it then names does not matter (that moves
// by one when its queue runs empty), only that it is the same number further on each time.
// Display times and the program's clock may have different zero points: only differences count.
class TurnClock {
public:
    // n: refreshes wanted for the last frame; held: the call waited for its moment
    void Answered(std::int64_t displayNs, std::int64_t calledNs, std::int64_t nowNs, double periodNs, int n, bool held) {
        if (!known_ || (n == 1 && !held)) {
            const double lead = static_cast<double>(displayNs - nowNs);
            natural_ = known_ && std::fabs(lead - natural_) < 0.5 * periodNs ? natural_ + 0.1 * (lead - natural_) : lead;
            known_ = true;
        }
        if (held) {
            const int step = static_cast<int>(static_cast<double>(displayNs - last_) / periodNs + 0.5);
            early_ += step < n ? 1 : 0;
            late_ += step > n ? 1 : 0;
            // one too near and the next too far: that call slipped over the change between two
            // refreshes from behind, so the beat sits just after it. The other way round: before.
            const int off = step < n ? -1 : step > n ? 1 : 0;
            if (off != 0 && off == -lastOff_) {
                place_ += off > 0 ? 0.06 : -0.06;
                place_ -= std::floor(place_);
                lastOff_ = 0;
            } else {
                lastOff_ = off;
            }
            wrong_ = 0.95 * wrong_ + (step != n ? 1.0 : 0.0);
            if (wrong_ > 6.0) {  // a bad place: right at the change from one refresh to the next
                place_ = place_ > 0.7 ? place_ - 0.7 : place_ + 0.25;
                wrong_ = 0.0;
            }
        }
        last_ = displayNs;
        // the beat's moment nearest to this call, from the refreshes as SteamVR names them
        const double at = static_cast<double>(displayNs - calledNs) - natural_ + place_ * periodNs;  // from the call on
        const double near = at - std::floor(at / periodNs + 0.5) * periodNs;
        // these times wobble by some tenths of a ms: follow them slowly
        beat_ = held && std::fabs(near) < 0.25 * periodNs ? plan_ + static_cast<std::int64_t>(0.1 * (static_cast<double>(calledNs - plan_) + near))
                                                          : calledNs + static_cast<std::int64_t>(near);
    }
    double HoldUs(int n, double periodNs, std::int64_t nowNs) {
        if (!known_ || n < 2) return 0.0;
        plan_ = beat_ + static_cast<std::int64_t>(n * periodNs);
        return static_cast<double>(plan_ - nowNs) / 1000.0;
    }
    double NaturalUs() const { return natural_ / 1000.0; }
    double Place() const { return place_; }
    int Early() const { return early_; }
    int Late() const { return late_; }

private:
    bool known_ = false;
    std::int64_t last_ = 0, beat_ = 0, plan_ = 0;
    double natural_ = 0.0, place_ = 0.3, wrong_ = 0.0;
    int early_ = 0, late_ = 0, lastOff_ = 0;
};

// vr.steady_fps (patch 0026): where the chip cannot keep the aimed speed, pairs were shown
// for 2 and 3 refreshes in turns, and the picture pulsed. One refresh more for every pair
// instead, until the work has fitted the shorter time again for a while. A return that
// fails soon after makes the next try wait twice as long.
class SteadyPace {
public:
    int Extra() const { return extra_; }
    // Per turn: was it missed (shown too long, or the old pair again), how long a pair's making
    // took from the request on (0 = not known), and how long it may take at one refresh less.
    void Note(bool missed, double workUs, double roomUs) {
        missed_ += 0.05 * ((missed ? 1.0 : 0.0) - missed_);
        if (sinceDown_ < 100000) ++sinceDown_;
        if (missed_ > 0.3 && extra_ < kMost) {
            wait_ = sinceDown_ < 240 ? (wait_ < 800 ? wait_ * 2 : 1600) : kFirstWait;
            ++extra_;
            missed_ = 0.0;
            fits_ = 0;
        } else if (extra_ > 0 && workUs > 0.0) {
            fits_ = workUs < roomUs ? fits_ + 1 : fits_ > 8 ? fits_ - 8 : 0;
            if (fits_ >= wait_) {
                --extra_;
                missed_ = 0.0;
                fits_ = 0;
                sinceDown_ = 0;
            }
        }
    }

private:
    static constexpr int kMost = 2, kFirstWait = 100;
    int extra_ = 0, fits_ = 0, wait_ = kFirstWait, sinceDown_ = 100000;
    double missed_ = 0.0;
};

}  // namespace lhobvr
