#pragma once
// LEGO The Hobbit VR, vr.side_events (BUG-015, host patch 0023): asks SteamVR for
// news on a thread of its own. The picture loop only empties the queue, so a slow
// answer no longer holds a picture up. Pure logic: the question itself is passed in.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace lhobvr {

template <class Event>
class SidePoll {
public:
    enum class Answer { News, Nothing, Stop };  // Stop: news too, but the last (an error)
    using Ask = std::function<Answer(Event&)>;
    using Slow = std::function<void(int64_t us)>;

    SidePoll() = default;
    SidePoll(const SidePoll&) = delete;
    SidePoll& operator=(const SidePoll&) = delete;
    ~SidePoll() { Stop(); }

    // slow(us) is called on the side thread for each question over slowUs.
    void Start(Ask ask, Slow slow, int64_t slowUs, std::chrono::milliseconds pause) {
        if (thread_.joinable()) return;
        stop_ = false;
        thread_ = std::thread([this, ask = std::move(ask), slow = std::move(slow), slowUs, pause] {
            while (!stop_) {
                Event e{};
                const auto from = std::chrono::steady_clock::now();
                const Answer a = ask(e);
                const int64_t us = std::chrono::duration_cast<std::chrono::microseconds>(
                                       std::chrono::steady_clock::now() - from).count();
                if (us > slowUs && slow) slow(us);
                if (a != Answer::Nothing) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    queue_.push_back(e);
                }
                if (a == Answer::Stop) return;
                if (a == Answer::Nothing) std::this_thread::sleep_for(pause);
            }
        });
    }

    void Stop() {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
    }

    bool Running() const { return thread_.joinable(); }

    // Oldest first; false = nothing new.
    bool Next(Event& out) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (queue_.empty()) return false;
        out = queue_.front();
        queue_.pop_front();
        return true;
    }

private:
    std::mutex mutex_;
    std::deque<Event> queue_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
};

}  // namespace lhobvr
