#include "diagnostics/frame_stats.h"

#include <windows.h>
#include <d3d9.h>

#include <algorithm>
#include <vector>

#include "core/config.h"
#include "diagnostics/log.h"

namespace lhobvr::frame_stats {
namespace {

constexpr double kWindowMs = 5000;
LONGLONG g_freq = 0, g_lastAfter = 0, g_before = 0, g_windowStart = 0;
std::vector<float> g_frames;  // after -> after, ms
double g_gameMs = 0, g_presentMs = 0;
double g_modMs = 0, g_modMax = 0;

// GPU time: first to last command of a frame, read back a few frames later so
// the measuring never makes the game wait.
struct GpuFrame {
    IDirect3DQuery9 *disjoint = nullptr, *freq = nullptr, *begin = nullptr, *end = nullptr;
    bool pending = false;
};
constexpr int kRing = 8;
GpuFrame g_ring[kRing];
int g_at = -1;
bool g_gpuFailed = false;
double g_gpuMs = 0;
unsigned g_gpuFrames = 0;

double Ms(LONGLONG ticks) { return ticks * 1000.0 / g_freq; }
LONGLONG Now() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

bool Create(IDirect3DDevice9* dev) {
    for (GpuFrame& f : g_ring)
        if (FAILED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &f.disjoint)) ||
            FAILED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &f.freq)) ||
            FAILED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &f.begin)) ||
            FAILED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &f.end)))
            return false;
    return true;
}

void Collect(GpuFrame& f) {
    BOOL disjoint = TRUE;
    UINT64 freq = 0, a = 0, b = 0;
    if (f.disjoint->GetData(&disjoint, sizeof(disjoint), 0) != S_OK || f.freq->GetData(&freq, sizeof(freq), 0) != S_OK ||
        f.begin->GetData(&a, sizeof(a), 0) != S_OK || f.end->GetData(&b, sizeof(b), 0) != S_OK)
        return;  // not ready: this sample is dropped
    if (!disjoint && freq && b > a) {
        g_gpuMs += (b - a) * 1000.0 / freq;
        ++g_gpuFrames;
    }
}

void GpuEnd() {
    if (g_at < 0) return;
    GpuFrame& f = g_ring[g_at];
    f.end->Issue(D3DISSUE_END);
    f.freq->Issue(D3DISSUE_END);
    f.disjoint->Issue(D3DISSUE_END);
    f.pending = true;
}

void GpuBegin(IDirect3DDevice9* dev) {
    if (g_gpuFailed) return;
    if (!g_ring[0].disjoint && !Create(dev)) {
        OnDeviceLost();
        g_gpuFailed = true;
        LOG_W("speed: the graphics card timers are not available");
        return;
    }
    g_at = (g_at + 1) % kRing;
    GpuFrame& f = g_ring[g_at];
    if (f.pending) Collect(f);
    f.pending = false;
    f.disjoint->Issue(D3DISSUE_BEGIN);
    f.begin->Issue(D3DISSUE_END);
}

}  // namespace

void BeforePresent(IDirect3DDevice9*) {
    if (!g_freq) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        g_freq = f.QuadPart;
    }
    GpuEnd();
    g_before = Now();
}

void AfterPresent(IDirect3DDevice9* dev) {
    const auto cfg = live_config::Get();
    const LONGLONG now = Now();
    if (g_lastAfter) {
        g_frames.push_back(static_cast<float>(Ms(now - g_lastAfter)));
        g_gameMs += Ms(g_before - g_lastAfter);
        g_presentMs += Ms(now - g_before);
    } else {
        g_windowStart = now;
    }
    g_lastAfter = now;
    if (Ms(now - g_windowStart) >= kWindowMs && !g_frames.empty()) {
        const size_t n = g_frames.size();
        if (cfg->GetBool("diagnostics.frame_stats")) {
            std::sort(g_frames.begin(), g_frames.end());
            // Uneven: pictures more than 3 ms away from the usual (median) time.
            const float med = g_frames[n / 2];
            unsigned uneven = 0;
            for (float f : g_frames)
                if (f > med + 3.0f || f < med - 3.0f) ++uneven;
            MEMORYSTATUSEX m{sizeof(m)};
            GlobalMemoryStatusEx(&m);
            char gpu[32] = "off";
            if (g_gpuFrames) sprintf_s(gpu, "%.2f", g_gpuMs / g_gpuFrames);
            LOG_I("speed: %.1f fps | frame ms avg %.2f p50 %.2f p99 %.2f max %.1f | uneven %u | game %.2f present %.2f gpu %s | "
                  "mod %.3f max %.2f | free address space %u MB",
                  n * 1000.0 / Ms(now - g_windowStart), Ms(now - g_windowStart) / n, g_frames[n / 2],
                  g_frames[(std::min)(n - 1, n * 99 / 100)], g_frames[n - 1], uneven, g_gameMs / n, g_presentMs / n, gpu,
                  g_modMs / n, g_modMax, static_cast<unsigned>(m.ullAvailVirtual >> 20));
        }
        g_frames.clear();
        g_gameMs = g_presentMs = g_gpuMs = 0;
        g_modMs = g_modMax = 0;
        g_gpuFrames = 0;
        g_windowStart = now;
    }
    if (cfg->GetBool("diagnostics.gpu_time")) GpuBegin(dev);
    else g_at = -1;
}

void AddModMs(double ms) {
    g_modMs += ms;
    if (ms > g_modMax) g_modMax = ms;
}

void OnDeviceLost() {
    for (GpuFrame& f : g_ring) {
        for (IDirect3DQuery9* q : {f.disjoint, f.freq, f.begin, f.end})
            if (q) q->Release();
        f = {};
    }
    g_at = -1;
}

}  // namespace lhobvr::frame_stats
