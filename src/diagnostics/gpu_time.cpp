#include "diagnostics/gpu_time.h"

#include <windows.h>
#include <d3d9.h>

#include <cstdint>

#include "core/config.h"
#include "diagnostics/log.h"

namespace lhobvr::gpu_time {
namespace {

constexpr int kRing = 8;
constexpr int kNotes = 5;
volatile LONG64 g_note[kNotes] = {};  // this frame so far  // read back a few frames later, never waiting
struct Slot {
    IDirect3DQuery9* disjoint = nullptr;
    IDirect3DQuery9* freq = nullptr;
    IDirect3DQuery9* begin = nullptr;
    IDirect3DQuery9* end = nullptr;
    bool used = false;
    long long note[kNotes] = {};  // what the mod sent to the card in this frame
};
Slot g_ring[kRing];
int g_head = 0;
IDirect3DDevice9* g_dev = nullptr;
bool g_failed = false;
bool g_open = false;  // a frame's begin stamp is issued
bool g_pending = false;  // Present done, next frame not opened yet
unsigned g_n = 0, g_over = 0, g_lost = 0;
double g_sum = 0, g_max = 0;
DWORD g_last = 0, g_minute = 0;
int g_logged = 0;

bool Make(IDirect3DDevice9* dev, Slot& s) {
    return SUCCEEDED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &s.disjoint)) &&
           SUCCEEDED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &s.freq)) &&
           SUCCEEDED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.begin)) &&
           SUCCEEDED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &s.end));
}

void Collect(Slot& s) {
    if (!s.used) return;
    BOOL disjoint = TRUE;
    UINT64 f = 0, b = 0, e = 0;
    if (s.disjoint->GetData(&disjoint, sizeof(disjoint), 0) != S_OK || s.freq->GetData(&f, sizeof(f), 0) != S_OK ||
        s.begin->GetData(&b, sizeof(b), 0) != S_OK || s.end->GetData(&e, sizeof(e), 0) != S_OK) {
        ++g_lost;  // not ready yet after kRing frames: skip it
        s.used = false;
        return;
    }
    s.used = false;
    if (disjoint || !f || e < b) return;
    const double ms = static_cast<double>(e - b) * 1000.0 / static_cast<double>(f);
    ++g_n;
    g_sum += ms;
    if (ms > g_max) g_max = ms;
    if (ms > 8.0) {
        ++g_over;
        const DWORD t = GetTickCount();
        if (t - g_minute > 60000) g_minute = t, g_logged = 0;
        if (g_logged++ < 60)
            LOG_I("gpu_time: spike - the graphics card spent %.1f ms on one game frame; the mod sent %lld texture levels (%.2f MB), %lld buffer pieces (%.2f MB), %lld new resources",
                  ms, s.note[0], s.note[1] / 1048576.0, s.note[2], s.note[3] / 1048576.0, s.note[4]);
    }
}

}  // namespace

void OnPresent(IDirect3DDevice9* dev) {
    if (g_failed || !live_config::Get()->GetBool("diagnostics.gpu_spikes")) return;
    if (dev != g_dev) {  // first frame, or a new device
        for (auto& s : g_ring) {
            if (s.disjoint) s.disjoint->Release();
            if (s.freq) s.freq->Release();
            if (s.begin) s.begin->Release();
            if (s.end) s.end->Release();
            s = Slot{};
        }
        g_dev = dev;
        g_open = false;
        g_pending = false;
        for (auto& s : g_ring)
            if (!Make(dev, s)) {
                g_failed = true;
                LOG_W("gpu_time: the graphics card can't give timestamps here - measurement off");
                return;
            }
        LOG_I("gpu_time: measuring the graphics card's time per game frame (diagnostics.gpu_spikes)");
    }
    if (g_open) {  // close this frame
        Slot& s = g_ring[g_head];
        s.end->Issue(D3DISSUE_END);
        s.disjoint->Issue(D3DISSUE_END);
        s.used = true;
        for (int i = 0; i < kNotes; ++i) s.note[i] = InterlockedExchange64(&g_note[i], 0);
        g_head = (g_head + 1) % kRing;
        g_open = false;
    }
    Collect(g_ring[g_head]);  // the oldest one, kRing frames ago
    g_pending = true;  // the next frame opens at its first SetViewport (its first work)
    const DWORD t = GetTickCount();
    if (!g_last) g_last = t;
    if (t - g_last >= 10000 && g_n) {
        LOG_I("gpu_time: last 10 s the graphics card spent %.2f ms per game frame on average, at most %.1f ms; %u frames over 8 ms (%u frames measured, %u not ready in time)",
              g_sum / g_n, g_max, g_over, g_n, g_lost);
        g_n = g_over = g_lost = 0;
        g_sum = g_max = 0;
        g_last = t;
    }
}

void Note(int kind, long long amount) {
    if (kind >= 0 && kind < kNotes) InterlockedAdd64(&g_note[kind], amount);
}

void OnFirstWork(IDirect3DDevice9* dev) {
    if (!g_pending || dev != g_dev || g_failed) return;
    g_pending = false;
    Slot& s = g_ring[g_head];
    s.disjoint->Issue(D3DISSUE_BEGIN);
    s.begin->Issue(D3DISSUE_END);
    s.freq->Issue(D3DISSUE_END);
    g_open = true;
}

}  // namespace lhobvr::gpu_time
