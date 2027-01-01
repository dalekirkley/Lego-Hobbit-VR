// vr.max_fps (patch 0025): show every 3D pair equally long, for example two refreshes
// of a 120 Hz headset for 60 pairs a second. Pure logic, unit tested.
#pragma once
#include <cmath>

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
    // How long to hold back before asking SteamVR for the next frame, `sinceUs` after it
    // gave the last one: it then gives the refresh that is n further on.
    double HoldUs(int n, double sinceUs) const {
        const double left = (n - 0.5) * period_ - sinceUs;
        return n > 1 && left > 0.0 ? left : 0.0;
    }
    double PeriodUs() const { return period_; }

private:
    double period_ = 0.0;
};

// vr.steady_fps (patch 0026): where the chip cannot keep the aimed speed, pairs were shown
// for 2 and 3 refreshes in turns, and the picture pulsed. One refresh more for every pair
// instead, until the work has fitted the shorter time again for a while. A return that
// fails soon after makes the next try wait twice as long.
class SteadyPace {
public:
    int Extra() const { return extra_; }
    // Per pair: for how many refreshes it was shown, and how long its making took from the
    // request on (0 = not known). base: refreshes per pair at the aimed speed.
    void Note(int shown, double workUs, int base, double periodUs) {
        const int n = base + extra_;
        missed_ += 0.05 * ((shown > n ? 1.0 : 0.0) - missed_);
        if (sinceDown_ < 100000) ++sinceDown_;
        if (missed_ > 0.3 && extra_ < kMost) {
            wait_ = sinceDown_ < 240 ? (wait_ < 800 ? wait_ * 2 : 1600) : kFirstWait;
            ++extra_;
            missed_ = 0.0;
            fits_ = 0;
        } else if (extra_ > 0 && workUs > 0.0) {
            fits_ = workUs < (n - 1) * periodUs ? fits_ + 1 : fits_ > 8 ? fits_ - 8 : 0;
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
