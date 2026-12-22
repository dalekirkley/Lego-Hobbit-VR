// BUG-015: cutscenes and the intro move unevenly at 144 pictures a second.
// Suspect: the game times them by how far its sound has played
// (IXAudio2SourceVoice::GetState -> SamplesPlayed, XAudio2 2.7), and that
// number moves in ~10 ms chunks, so each picture gets one chunk or two.
//
// diagnostics.audio_clock: counts the game's GetState calls and how often
// the answer actually changes, with the callers (log every 10 s).
// cutscene.smooth_audio_clock: the game gets a smooth SamplesPlayed instead:
// the real value plus the real time since it last changed, never more than
// one chunk ahead and never backwards. Sound itself is untouched.
//
// The voice's methods are found on a voice of our own (a silent XAudio2 2.7
// engine made once at start-up, then released); XAudio2 2.7 shares one
// method table for all source voices.
#include "audio/audio_clock.h"

#include <windows.h>
#include <mmsystem.h>
#include <objbase.h>
#include <mmreg.h>
#include <cstdio>
#include <intrin.h>

#include <MinHook.h>

#include <atomic>
#include <cstdint>
#include <unordered_map>

#include "core/config.h"
#include "core/time_scale.h"
#include "diagnostics/log.h"

namespace lhobvr::audio_clock {
namespace {

// ---- XAudio2 2.7 (DirectX SDK June 2010) minimal declarations --------------
const CLSID kClsidXAudio2_7 = {0x5a508685, 0xa254, 0x4fba, {0x9b, 0x82, 0x9a, 0x24, 0xb0, 0x03, 0x06, 0xaf}};
const IID kIidIXAudio2 = {0x8bcf1f58, 0x9fe7, 0x4583, {0x8a, 0xc6, 0xe2, 0xad, 0xc4, 0x65, 0xc8, 0xbb}};
struct VoiceState {  // XAUDIO2_VOICE_STATE
    void* pCurrentBufferContext;
    UINT32 BuffersQueued;
    UINT64 SamplesPlayed;
};
struct VoiceDetails {  // XAUDIO2_VOICE_DETAILS (2.7)
    UINT32 CreationFlags;
    UINT32 InputChannels;
    UINT32 InputSampleRate;
};
// vtable slots
constexpr int kEngineInitialize = 5, kEngineCreateSource = 8, kEngineCreateMaster = 10;
constexpr int kVoiceGetDetails = 0, kVoiceDestroy = 18, kSourceGetState = 25, kSourceGetFreqRatio = 27;

using GetState_t = void(STDMETHODCALLTYPE*)(void* voice, VoiceState* st);
using GetDetails_t = void(STDMETHODCALLTYPE*)(void* voice, VoiceDetails* d);
using GetRatio_t = void(STDMETHODCALLTYPE*)(void* voice, float* r);
GetState_t g_realGetState = nullptr;
GetDetails_t g_getDetails = nullptr;
GetRatio_t g_getRatio = nullptr;

bool g_diag = false;
LONGLONG g_freq = 1;

struct Smooth {
    UINT64 real = 0;       // last real SamplesPlayed
    LONGLONG realAt = 0;   // real QPC when it last changed
    UINT64 out = 0;        // last value handed out
    UINT32 rate = 0;       // samples per second
    int64_t lastFrame = 0; // game frame start at the last answer
    double ahead = 0.0;    // samples the game is shown ahead of the sound (fast-forward)
};
std::atomic<double> g_ffSpeed{1.0};
SRWLOCK g_lock = SRWLOCK_INIT;
std::unordered_map<void*, Smooth> g_voices;

// diagnostics
volatile LONG g_calls = 0, g_changes = 0, g_smoothed = 0;
struct Caller { void* at; LONG n; };
Caller g_callers[8] = {};
SRWLOCK g_callerLock = SRWLOCK_INIT;

void NoteCaller(void* at) {
    AcquireSRWLockExclusive(&g_callerLock);
    for (auto& c : g_callers) {
        if (c.at == at) { ++c.n; ReleaseSRWLockExclusive(&g_callerLock); return; }
        if (!c.at) { c.at = at, c.n = 1; ReleaseSRWLockExclusive(&g_callerLock); return; }
    }
    ReleaseSRWLockExclusive(&g_callerLock);
}

void STDMETHODCALLTYPE HookGetState(void* voice, VoiceState* st) {
    g_realGetState(voice, st);
    if (!st) return;
    const auto cfg = live_config::Get();
    const bool smooth = cfg->GetBool("cutscene.smooth_audio_clock");
    const double ff = g_ffSpeed.load();
    if (!smooth && !g_diag && ff == 1.0) return;
    const LONGLONG now = time_scale::RealQpc();
    AcquireSRWLockExclusive(&g_lock);
    Smooth& s = g_voices[voice];
    const bool fresh = s.rate == 0 || st->SamplesPlayed < s.real;  // new voice, or restarted
    if (fresh && g_getDetails) {
        VoiceDetails d{};
        g_getDetails(voice, &d);
        float r = 1.0f;
        if (g_getRatio) g_getRatio(voice, &r);
        s.rate = static_cast<UINT32>(d.InputSampleRate * (r > 0.0f ? r : 1.0f));
        s.out = 0;
        s.ahead = 0.0;
    }
    const bool changed = st->SamplesPlayed != s.real || fresh;
    if (changed) s.real = st->SamplesPlayed, s.realAt = now;
    if (g_diag) {
        InterlockedIncrement(&g_calls);
        if (changed) InterlockedIncrement(&g_changes);
        NoteCaller(_ReturnAddress());
    }
    if ((smooth || ff != 1.0) && s.rate) {  // fast-forward always takes this path
        // advance by the game's own (even) frame clock, gently pulled toward
        // the real position, never backwards, at most 30 ms off the truth
        int64_t gf = 1;
        const int64_t frame = time_scale::GameFrameStart(&gf);
        const UINT64 lim = s.rate * 3 / 100;
        if (fresh || s.out == 0 || s.lastFrame == 0) {
            s.out = st->SamplesPlayed;
        } else if (frame != s.lastFrame) {
            double step = static_cast<double>(frame - s.lastFrame) / static_cast<double>(gf) * s.rate;
            if (step < 0.0) step = 0.0;
            if (step > 0.1 * s.rate) step = 0.1 * s.rate;  // hitch: don't run away
            if (ff > 1.0) s.ahead += step * (ff - 1.0), step *= ff;  // hold-to-fast-forward
            double v = static_cast<double>(s.out) + step;
            const double target = static_cast<double>(st->SamplesPlayed) + s.ahead + s.rate * 0.005;  // middle of a chunk
            v += (target - v) * 0.05;
            if (v < static_cast<double>(s.out)) v = static_cast<double>(s.out);
            s.out = static_cast<UINT64>(v);
        }
        s.lastFrame = frame;
        const UINT64 truth = st->SamplesPlayed + static_cast<UINT64>(s.ahead);
        if (s.out + lim < truth) s.out = truth - lim;
        if (s.out > truth + lim) s.out = truth + lim;
        if (s.out != st->SamplesPlayed) InterlockedIncrement(&g_smoothed);
        st->SamplesPlayed = s.out;
    }
    ReleaseSRWLockExclusive(&g_lock);
}

// One silent voice of our own, to find the method table (own thread: COM).
DWORD WINAPI FindVoiceMethods(void*) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IUnknown* eng = nullptr;
    HRESULT hr = CoCreateInstance(kClsidXAudio2_7, nullptr, CLSCTX_INPROC_SERVER, kIidIXAudio2, reinterpret_cast<void**>(&eng));
    if (FAILED(hr) || !eng) {
        LOG_W("audio_clock: XAudio2 2.7 not available (0x%08lX) - cutscene clock left alone", hr);
        if (SUCCEEDED(co)) CoUninitialize();
        return 0;
    }
    void** vt = *reinterpret_cast<void***>(eng);
    using Init_t = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, UINT32);
    using Master_t = HRESULT(STDMETHODCALLTYPE*)(void*, void**, UINT32, UINT32, UINT32, UINT32, const void*);
    using Source_t = HRESULT(STDMETHODCALLTYPE*)(void*, void**, const WAVEFORMATEX*, UINT32, float, void*, const void*, const void*);
    void* master = nullptr;
    void* source = nullptr;
    hr = reinterpret_cast<Init_t>(vt[kEngineInitialize])(eng, 0, 0x1 /*XAUDIO2_DEFAULT_PROCESSOR*/);
    if (SUCCEEDED(hr)) hr = reinterpret_cast<Master_t>(vt[kEngineCreateMaster])(eng, &master, 0, 0, 0, 0, nullptr);
    if (SUCCEEDED(hr)) {
        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_PCM, wf.nChannels = 1, wf.nSamplesPerSec = 44100, wf.wBitsPerSample = 16;
        wf.nBlockAlign = 2, wf.nAvgBytesPerSec = 88200;
        hr = reinterpret_cast<Source_t>(vt[kEngineCreateSource])(eng, &source, &wf, 0, 2.0f, nullptr, nullptr, nullptr);
    }
    if (SUCCEEDED(hr) && source) {
        void** svt = *reinterpret_cast<void***>(source);
        g_getDetails = reinterpret_cast<GetDetails_t>(svt[kVoiceGetDetails]);
        g_getRatio = reinterpret_cast<GetRatio_t>(svt[kSourceGetFreqRatio]);
        const bool ok = MH_CreateHook(svt[kSourceGetState], reinterpret_cast<void*>(&HookGetState),
                                      reinterpret_cast<void**>(&g_realGetState)) == MH_OK &&
                        MH_EnableHook(svt[kSourceGetState]) == MH_OK;
        LOG_I("audio_clock: %s (cutscene.smooth_audio_clock %s, diagnostics.audio_clock %s)",
              ok ? "hooked the sound voices' play position" : "could NOT hook the play position",
              live_config::Get()->GetBool("cutscene.smooth_audio_clock") ? "on" : "off", g_diag ? "on" : "off");
    } else {
        LOG_W("audio_clock: could not make a test voice (0x%08lX) - cutscene clock left alone", hr);
    }
    using Destroy_t = void(STDMETHODCALLTYPE*)(void*);
    if (source) reinterpret_cast<Destroy_t>((*reinterpret_cast<void***>(source))[kVoiceDestroy])(source);
    if (master) reinterpret_cast<Destroy_t>((*reinterpret_cast<void***>(master))[kVoiceDestroy])(master);
    eng->Release();
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}

}  // namespace

void Install() {
    static bool done = false;
    if (done) return;
    done = true;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_freq = f.QuadPart;
    g_diag = live_config::Get()->GetBool("diagnostics.audio_clock");
    if (!live_config::Get()->GetBool("cutscene.smooth_audio_clock") && !g_diag) {
        LOG_I("audio_clock: off (cutscene.smooth_audio_clock and diagnostics.audio_clock off)");
        return;
    }
    HANDLE t = CreateThread(nullptr, 0, &FindVoiceMethods, nullptr, 0, nullptr);
    if (t) {
        WaitForSingleObject(t, 3000);
        CloseHandle(t);
    }
}

void SetFastForward(double speed) { g_ffSpeed.store(speed > 1.0 ? speed : 1.0); }

void LogStats() {
    if (!g_diag) return;
    static DWORD last = 0;
    const DWORD now = GetTickCount();
    if (now - last < 10000) return;
    last = now;
    char buf[256];
    int n = 0;
    AcquireSRWLockExclusive(&g_callerLock);
    for (auto& c : g_callers)
        if (c.at && n < 200) n += sprintf_s(buf + n, sizeof(buf) - n, " %p x%ld", c.at, c.n), c.n = 0;
    ReleaseSRWLockExclusive(&g_callerLock);
    LOG_I("audio_clock: last 10 s %ld play-position reads, the real value changed %ld times, %ld answers smoothed; callers:%s",
          InterlockedExchange(&g_calls, 0), InterlockedExchange(&g_changes, 0), InterlockedExchange(&g_smoothed, 0),
          n ? buf : " none");
}

}  // namespace lhobvr::audio_clock
