#pragma once
// LEGO The Hobbit VR, vr.loss_trace (BUG-015, host patch 0022): a small black box.
// Keeps the timing of the last headset frames; when SteamVR's reserve picture is
// lost, that history goes to the log, so the frame that cost it can be found.
// Pure logic: no clock, no SteamVR, no Direct3D.
#include <cstdint>
#include <cstdio>
#include <string>

namespace lhobvr {

struct FrameTrace {
    uint64_t id = 0;
    int64_t startUs = 0;     // when xrWaitFrame was called
    uint32_t waitUs = 0;     // inside xrWaitFrame
    uint32_t inputUs = 0;    // controllers and head
    uint32_t busyUs = 0;     // all of our own work, input included
    uint32_t endUs = 0;      // inside xrEndFrame
    int64_t displayUs = 0;   // the display moment SteamVR asked for
    int64_t submitUs = 0;    // when our GPU work was handed over (0 = none)
};

class LossTrace {
public:
    static constexpr int kFrames = 32;  // the loss is noticed about 11 frames late

    void Add(const FrameTrace& f) {
        ring_[count_ % kFrames] = f;
        ++count_;
    }

    // One line, oldest first: start of the frame relative to the newest (ms), then
    // wait/input/busy/end/graphics-card-done (ms), and "dN" when the display
    // moment moved by anything but one headset frame. done(id) = when the graphics
    // card finished that frame (same clock), 0 = not known.
    template <class Done>
    std::string Text(double periodUs, Done done) const {
        const uint64_t n = count_ < kFrames ? count_ : kFrames;
        if (n == 0) return {};
        const FrameTrace& last = ring_[(count_ - 1) % kFrames];
        std::string s = "ms: start wait/input/busy/end/gpu |";
        char t[96];
        for (uint64_t i = count_ - n; i < count_; ++i) {
            const FrameTrace& f = ring_[i % kFrames];
            const int64_t d = done(f.id);
            snprintf(t, sizeof(t), " %.0f %.1f/%.1f/%.1f/%.1f/", static_cast<double>(f.startUs - last.startUs) / 1000.0,
                     f.waitUs / 1000.0, f.inputUs / 1000.0, f.busyUs / 1000.0, f.endUs / 1000.0);
            s += t;
            if (d != 0 && f.submitUs != 0) {
                snprintf(t, sizeof(t), "%.1f", static_cast<double>(d - f.submitUs) / 1000.0);
                s += t;
            } else {
                s += "?";
            }
            if (i > count_ - n && periodUs > 0) {
                const double step = static_cast<double>(f.displayUs - ring_[(i - 1) % kFrames].displayUs) / periodUs;
                if (step < 0.75 || step > 1.25) {
                    snprintf(t, sizeof(t), " d%.1f", step);
                    s += t;
                }
            }
            s += " |";
        }
        return s;
    }

private:
    FrameTrace ring_[kFrames]{};
    uint64_t count_ = 0;
};

}  // namespace lhobvr
