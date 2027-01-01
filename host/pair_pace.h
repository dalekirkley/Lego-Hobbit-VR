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
    // gave the last one: it then gives the refresh that is RefreshesPerPair further on.
    double HoldUs(int maxFps, double sinceUs) const {
        const int n = RefreshesPerPair(maxFps);
        const double left = (n - 0.5) * period_ - sinceUs;
        return n > 1 && left > 0.0 ? left : 0.0;
    }
    double PeriodUs() const { return period_; }

private:
    double period_ = 0.0;
};

}  // namespace lhobvr
