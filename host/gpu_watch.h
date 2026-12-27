#pragma once
// LEGO The Hobbit VR, vr.loss_trace (BUG-015, host patch 0022): notes when the
// graphics card finished each of our headset frames, without holding anything up:
// a fence per frame, and a thread of its own that sleeps until it is reached.
#include <Windows.h>
#include <d3d11_4.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdint>
#include <thread>

namespace lhobvr {

class GpuWatch {
public:
    using Clock = int64_t (*)();  // microseconds
    GpuWatch() = default;
    GpuWatch(const GpuWatch&) = delete;
    GpuWatch& operator=(const GpuWatch&) = delete;
    ~GpuWatch() { Stop(); }

    bool Start(ID3D11Device* device, ID3D11DeviceContext* context, Clock clock) {
        Microsoft::WRL::ComPtr<ID3D11Device5> d5;
        if (!device || !context || FAILED(device->QueryInterface(IID_PPV_ARGS(&d5))) ||
            FAILED(context->QueryInterface(IID_PPV_ARGS(&context_))) ||
            FAILED(d5->CreateFence(0, D3D11_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_))))
            return false;
        reached_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!reached_) return false;
        clock_ = clock;
        thread_ = std::thread([this] { Run(); });
        return true;
    }

    void Stop() {
        if (thread_.joinable()) {
            stop_ = true;
            SetEvent(reached_);
            thread_.join();
        }
        if (reached_) CloseHandle(reached_);
        reached_ = nullptr;
    }

    // Call before Flush, with ids that go up by one or more.
    void Mark(uint64_t id) {
        if (reached_) context_->Signal(fence_.Get(), id);
    }

    // When the graphics card finished frame `id`; 0 = not yet, or too long ago.
    int64_t Done(uint64_t id) const {
        const Slot& s = slots_[id % kSlots];
        return s.id.load(std::memory_order_acquire) == id ? s.at.load(std::memory_order_relaxed) : 0;
    }

private:
    static constexpr int kSlots = 128;
    struct Slot {
        std::atomic<uint64_t> id{0};
        std::atomic<int64_t> at{0};
    };

    void Run() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        uint64_t seen = 0;
        while (!stop_) {
            if (FAILED(fence_->SetEventOnCompletion(seen + 1, reached_))) return;
            WaitForSingleObject(reached_, INFINITE);
            const int64_t now = clock_();
            const uint64_t done = fence_->GetCompletedValue();
            if (done == UINT64_MAX) return;  // graphics device lost
            if (done > seen + kSlots) seen = done - kSlots;
            for (uint64_t id = seen + 1; id <= done; ++id) {
                Slot& s = slots_[id % kSlots];
                s.at.store(now, std::memory_order_relaxed);
                s.id.store(id, std::memory_order_release);
            }
            if (done > seen) seen = done;
        }
    }

    Microsoft::WRL::ComPtr<ID3D11DeviceContext4> context_;
    Microsoft::WRL::ComPtr<ID3D11Fence> fence_;
    HANDLE reached_ = nullptr;
    Clock clock_ = nullptr;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    Slot slots_[kSlots];
};

}  // namespace lhobvr
