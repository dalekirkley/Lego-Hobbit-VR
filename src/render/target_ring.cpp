#include "render/target_ring.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/config.h"
#include "diagnostics/log.h"
#include "render/tabletop.h"

namespace lhobvr::target_ring {
namespace {

constexpr UINT kViewProjReg = 0;  // view-projection = c0..c3, view = c4..c7, camera position = c8 (rows; place * matrix)
constexpr UINT kViewReg = 4;
constexpr UINT kWorldReg = 48;    // world = c48..c51 (rows: x, y, z axis, place)
constexpr UINT kRingTriangles = 2;
// Where the game puts its aiming mark (measured 2026-12-22, Legolas' bow): a flat square
// 1.0 in front of its own camera, size 0.158, turning in place - the same distance and
// size as the hearts and faces of the HUD, which do not turn. Harry Potter's rings: 0.92..0.99.
constexpr float kNear = 0.85f, kFar = 1.05f;
constexpr float kMinScale = 0.03f, kMaxScale = 0.19f;
constexpr float kMinStep = 0.5f, kMaxStep = 4.0f;  // spin change between frames that counts as spinning (deg)
constexpr int kSpinFrames = 6;                     // ... for this many frames in a row, the same way round
constexpr float kSameDirCos = 0.990f;              // same place on screen: within ~8 degrees
constexpr int kTracks = 4;
constexpr double kStaleMs = 1000;  // a ring unseen this long is gone (a hitch or a snapshot can stall ~200 ms)
constexpr int kCands = 48;
constexpr int kCoarse = 24, kFine = 16, kProbes = kCoarse + kFine;

bool g_on = false;      // render.target_ring_depth, in the 3D view
bool g_stereo = false;  // ...and a mark is being followed
bool g_debugOn = false;
float g_view[12] = {};      // this frame's eye camera as the scene was drawn with it (axes in the world, translation in [3])
float g_eyeVP[16], g_eyeV[16];  // this frame's scene view-projection and view, as the game set them
bool g_haveVP = false, g_probed = false;
IDirect3DSurface9 *g_sceneRT = nullptr, *g_sceneDS = nullptr;  // what the scene was drawn into (this frame only, not owned)
unsigned g_frame = 0;

// The square being drawn now.
float g_orig[12];   // its place as rows (x, y, z axis in columns 0..2, position in [3], [7], [11])
float g_fixed[12];  // corrected
float g_game[16];   // the camera it was drawn for: right, up, forward, place
float g_ndc[2];     // where its middle sits on the game's flat screen (-1..1)

// Squares seen this frame and last frame (the other eye), to spot spinning ones.
struct Cand {
    float spin, scale, dir[3];
};
Cand g_prev[kCands], g_cur[kCands];
int g_prevN = 0, g_curN = 0;

// Depth probes: just before the game clears depth for its HUD layer, small invisible
// squares are drawn at points along a ring's line of sight, each counted by an
// occlusion query. The first one hidden by the scene marks the visible surface under
// the ring's centre (scenery included). Read back the next time the same eye is drawn.
struct ProbeSet {
    IDirect3DQuery9* q[kProbes] = {};
    float dist[kProbes] = {};
    bool issued[kProbes] = {};
};

// One ring followed over frames (the big and the small ring are two tracks).
struct Track {
    bool used = false;
    float spin = 0, scale = 0, dir[3] = {};
    double ms = -1e9;              // last drawn
    unsigned frame = 0;            // frame it was last matched in
    int still = 0;                 // frames in a row without turning
    int spins = 0;                 // frames in a row it turned by a ring's step, the same way round
    float lastStep = 0;            // signed turn last frame
    float lineC[3] = {}, lineDir[3] = {}, d0 = 0;  // shared line of sight (last draw)
    double lineMs = -1e9;
    float dist = 0;                // smoothed distance along the line (0: none yet)
    float surface = 0;             // nearest probe result of the last 200 ms
    double surfaceMs = -1e9;
    // PLAYTEST-8g: at an object's edge the probes hit the object in one round and the
    // wall behind in the next (the eyes' lines differ a little) - the nearest hit of the
    // last 200 ms wins
    float recent[8] = {};
    double recentMs[8] = {-1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9, -1e9};
    int recentNext = 0;
    ProbeSet probe[2];
};
Track g_tracks[kTracks];
bool g_probesOff = false;

// Diagnostics
unsigned g_moved = 0, g_missed = 0, g_still = 0, g_probeRounds = 0, g_probeHits = 0;
DWORD g_lastLog = 0;
float g_lastFrom = 0, g_lastTo = 0;
int g_debugLines = 0;
bool DebugLine() { return g_debugOn && g_debugLines++ < 400; }

double NowMs() {
    static LARGE_INTEGER f{};
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
}

// Camera position from the view rows: C = -R^T T.
void CameraPos(float c[3]) {
    for (int j = 0; j < 3; ++j)
        c[j] = -(g_view[0 * 4 + j] * g_view[0 * 4 + 3] + g_view[1 * 4 + j] * g_view[1 * 4 + 3] +
                 g_view[2 * 4 + j] * g_view[2 * 4 + 3]);
}

// The frame marks are recognised and followed in: the camera the game drew them for.
// Rows like g_view: axes in the world, translation -axis.position.
float g_ref[12] = {};
void UpdateRef() {
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) g_ref[r * 4 + c] = g_game[r * 4 + c];
        g_ref[r * 4 + 3] = -(g_game[r * 4] * g_game[12] + g_game[r * 4 + 1] * g_game[13] + g_game[r * 4 + 2] * g_game[14]);
    }
}

void ToView(const float* w, float v[3]) {
    for (int r = 0; r < 3; ++r) v[r] = g_ref[r * 4] * w[3] + g_ref[r * 4 + 1] * w[7] + g_ref[r * 4 + 2] * w[11] + g_ref[r * 4 + 3];
}

float Scale(const float* w) { return std::sqrt(w[0] * w[0] + w[4] * w[4] + w[8] * w[8]); }

// In-plane turn of a camera-facing square (degrees): its x axis seen from the camera.
float Spin(const float* w) {
    const float ax = g_ref[0] * w[0] + g_ref[1] * w[4] + g_ref[2] * w[8];
    const float ay = g_ref[4] * w[0] + g_ref[5] * w[4] + g_ref[6] * w[8];
    return std::atan2(ay, ax) * 57.29578f;
}

float SignedStep(float a, float b) {
    float d = std::fmod(a - b, 360.0f);
    if (d > 180) d -= 360;
    if (d <= -180) d += 360;
    return d;
}

float AngleStep(float a, float b) {
    float d = std::fmod(a - b, 360.0f);
    if (d > 180) d -= 360;
    if (d <= -180) d += 360;
    return std::fabs(d);
}

bool Similar(const Cand& a, float spin, float scale, const float dir[3], float maxStep) {
    const float r = scale / a.scale;
    if (r < 0.7f || r > 1.43f) return false;
    if (a.dir[0] * dir[0] + a.dir[1] * dir[1] + a.dir[2] * dir[2] < kSameDirCos) return false;
    return AngleStep(spin, a.spin) <= maxStep;
}

// Find (or start) the track for a square drawn now: true when it is a ring (has spun
// steadily for kSpinFrames frames).
Track* MatchTrack(float spin, float scale, const float dir[3], double now, bool spinning) {
    Track* best = nullptr;
    float bestStep = 1e9f;
    for (Track& t : g_tracks) {
        if (!t.used || now - t.ms > kStaleMs || t.frame == g_frame) continue;  // one draw per track per frame
        const Cand c{t.spin, t.scale, {t.dir[0], t.dir[1], t.dir[2]}};
        if (!Similar(c, spin, scale, dir, kMaxStep)) continue;
        const float st = AngleStep(spin, t.spin);
        if (st < bestStep) bestStep = st, best = &t;
    }
    if (best) {
        const float step = SignedStep(spin, best->spin);
        const bool turned = std::fabs(step) >= kMinStep && std::fabs(step) <= kMaxStep &&
                            (best->lastStep == 0 || (step > 0) == (best->lastStep > 0));
        // A ring turns every frame; a square that stops turning for 3 frames (e.g. a still
        // piece of the spell-charge meter that matched a ring passing through the same
        // angle) is no longer taken for a ring.
        best->still = turned ? 0 : best->still + 1;
        best->spins = turned ? best->spins + 1 : (best->spins >= kSpinFrames && best->still < 3 ? best->spins : 0);
        best->lastStep = step;
    }
    if (!best && spinning) {  // a new candidate ring: the oldest slot
        // A free or stale slot, else the oldest that is not a ring; never a ring still on screen.
        for (Track& t : g_tracks) {
            const bool live = t.used && now - t.ms < kStaleMs;
            if (live && t.spins >= kSpinFrames) continue;
            if (!best || (!live && best->used && now - best->ms < kStaleMs) || (live == (best->used && now - best->ms < kStaleMs) && t.ms < best->ms))
                best = &t;
        }
        if (!best) return nullptr;
        best->used = true;
        best->spins = 1;
        best->still = 0;
        best->lastStep = 0;
        best->dist = 0;
        best->surfaceMs = -1e9;
        for (double& m : best->recentMs) m = -1e9;
        best->lineMs = -1e9;
        for (ProbeSet& p : best->probe)
            for (bool& b : p.issued) b = false;
    }
    if (best) {
        best->spin = spin, best->scale = scale, best->ms = now, best->frame = g_frame;
        memcpy(best->dir, dir, sizeof(best->dir));
    }
    return best;
}

bool Place(Track& tr, int eye, double now) {
    const float t[3] = {g_orig[3], g_orig[7], g_orig[11]};
    // The game works out the target's spot on its flat screen with its own camera, not
    // the eye's (measured 2026-12-22: head moved 25 cm and turned 25 degrees, the spot
    // stayed put to 0.0001). So the target lies on the line from the game camera through
    // the mark, for both eyes, and the head plays no part. (Harry Potter's came from the
    // previous frame's eye: its votes and lens sums are not needed here.)
    const float gc[3] = {g_game[12], g_game[13], g_game[14]};
    const float rel[3] = {t[0] - gc[0], t[1] - gc[1], t[2] - gc[2]};
    const float d0 = std::sqrt(rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
    if (d0 < 1e-3f) return false;
    const float* mc = gc;
    const float dir[3] = {rel[0] / d0, rel[1] / d0, rel[2] / d0};
    memcpy(tr.lineC, gc, sizeof(gc));
    memcpy(tr.lineDir, dir, sizeof(dir));
    tr.d0 = d0, tr.lineMs = now;
    float target = 0;
    const char* how = "nothing, holding";
    if (now - tr.surfaceMs < kStaleMs && tr.surface > d0 * 1.02f) {
        target = tr.surface, how = "surface at";
    }
    if (target > 0) tr.dist = tr.dist > 0 ? tr.dist + (target - tr.dist) * 0.25f : target;  // glide, ~30 ms
    if (DebugLine())
        LOG_I("target_ring debug: ring %d eye %d scale %.3f, %.3f from the game camera %.3f %.3f %.3f; %s %.3f, using %.3f "
              "-> at %.3f %.3f %.3f",
              static_cast<int>(&tr - g_tracks), eye, Scale(g_orig), d0, gc[0], gc[1], gc[2], how, target, tr.dist,
              mc[0] + dir[0] * tr.dist, mc[1] + dir[1] * tr.dist, mc[2] + dir[2] * tr.dist);
    if (tr.dist <= 0) return false;  // nothing found since the ring appeared
    // On the line at the target, the size it has for the game camera there, turned from
    // facing the game camera to facing this eye (the same turn for both eyes).
    float q[3];
    for (int i = 0; i < 3; ++i) q[i] = mc[i] + dir[i] * tr.dist;
    // same angle the ring covers for the game camera, at the target's distance from this eye
    float cam[3];
    CameraPos(cam);
    const float k = std::sqrt((q[0] - cam[0]) * (q[0] - cam[0]) + (q[1] - cam[1]) * (q[1] - cam[1]) +
                              (q[2] - cam[2]) * (q[2] - cam[2])) / d0;
    float turn[3][3];  // eye axes (world) times game-camera axes: Reye^T * Rgame
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b)
            turn[a][b] = g_view[0 * 4 + a] * g_game[0 * 4 + b] + g_view[1 * 4 + a] * g_game[1 * 4 + b] +
                         g_view[2 * 4 + a] * g_game[2 * 4 + b];
    const bool face = live_config::Get()->GetBool("render.target_ring_face_eye");
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const float m = face ? turn[r][0] * g_orig[0 * 4 + c] + turn[r][1] * g_orig[1 * 4 + c] + turn[r][2] * g_orig[2 * 4 + c]
                                 : g_orig[r * 4 + c];
            g_fixed[r * 4 + c] = m * k;
        }
        g_fixed[r * 4 + 3] = q[r];
    }
    g_lastFrom = d0, g_lastTo = tr.dist;
    return true;
}

// Read a track's last probes for this eye: the distance of the first hidden one.
void ReadProbes(Track& tr, ProbeSet& ps) {
    DWORD count[kProbes] = {};
    DWORD most = 0;
    bool any = false;
    for (int i = 0; i < kProbes; ++i) {
        if (!ps.issued[i]) continue;
        if (ps.q[i]->GetData(&count[i], sizeof(DWORD), 0) != S_OK) {  // not ready: drop this round
            for (bool& b : ps.issued) b = false;
            return;
        }
        any = true;
        if (count[i] > most) most = count[i];
    }
    if (!any || most == 0) {
        for (bool& b : ps.issued) b = false;
        return;
    }
    float hidden = 1e9f, visibleBelow = 0;
    for (int i = 0; i < kProbes; ++i)
        if (ps.issued[i] && count[i] * 2 <= most && ps.dist[i] < hidden) hidden = ps.dist[i];
    for (int i = 0; i < kProbes; ++i)
        if (ps.issued[i] && count[i] * 2 > most && ps.dist[i] < hidden && ps.dist[i] > visibleBelow)
            visibleBelow = ps.dist[i];
    ++g_probeRounds;
    if (DebugLine()) {
        char line[1024];
        int n = 0;
        for (int i = 0; i < kProbes && n < 900; ++i)
            if (ps.issued[i]) n += sprintf_s(line + n, sizeof(line) - n, " %.2f:%lu", ps.dist[i], count[i]);
        LOG_I("target_ring debug: ring %d probes (distance:pixels)%s", static_cast<int>(&tr - g_tracks), line);
    }
    if (hidden < 1e9f) {
        const double now = NowMs();
        tr.recent[tr.recentNext] = visibleBelow > 0 ? (hidden + visibleBelow) * 0.5f : hidden;
        tr.recentMs[tr.recentNext] = now;
        tr.recentNext = (tr.recentNext + 1) % 8;
        float nearest = 1e9f;
        for (int i = 0; i < 8; ++i)
            if (now - tr.recentMs[i] < 200.0) nearest = std::fmin(nearest, tr.recent[i]);
        tr.surface = nearest;
        tr.surfaceMs = now;
        ++g_probeHits;
    }
    for (bool& b : ps.issued) b = false;
}

void IssueProbes(IDirect3DDevice9* d, int eye) {
    const double now = NowMs();
    bool want = false;
    for (Track& tr : g_tracks) {
        if (!tr.used) continue;
        ProbeSet& ps = tr.probe[eye];
        if (!ps.q[0]) {
            for (auto& q : ps.q)
                if (FAILED(d->CreateQuery(D3DQUERYTYPE_OCCLUSION, &q))) {
                    LOG_E("target_ring: occlusion queries not available; depth probes off");
                    g_probesOff = true;
                    return;
                }
        }
        ReadProbes(tr, ps);
        if (now - tr.lineMs < kStaleMs && tr.d0 > 0) want = true;
    }
    if (!want || !g_haveVP) return;
    // what the scene was drawn into, for as long as the squares take
    IDirect3DSurface9 *rt = nullptr, *ds = nullptr;
    D3DVIEWPORT9 oldVP, vp;
    d->GetViewport(&oldVP);
    d->GetRenderTarget(0, &rt);
    d->GetDepthStencilSurface(&ds);
    const bool swap = rt != g_sceneRT || ds != g_sceneDS;
    if (swap) d->SetRenderTarget(0, g_sceneRT), d->SetDepthStencilSurface(g_sceneDS);
    D3DSURFACE_DESC sd{};
    g_sceneRT->GetDesc(&sd);
    vp = {0, 0, sd.Width, sd.Height, 0.0f, 1.0f};
    d->SetViewport(&vp);
    // Save what we change; set it back through the device (other modules mirror some of it).
    static const D3DRENDERSTATETYPE rs[] = {D3DRS_ZENABLE, D3DRS_ZFUNC, D3DRS_ZWRITEENABLE, D3DRS_COLORWRITEENABLE,
                                            D3DRS_STENCILENABLE, D3DRS_ALPHATESTENABLE, D3DRS_ALPHABLENDENABLE,
                                            D3DRS_CULLMODE, D3DRS_SCISSORTESTENABLE, D3DRS_FOGENABLE,
                                            D3DRS_CLIPPLANEENABLE};
    constexpr int kRS = sizeof(rs) / sizeof(rs[0]);
    DWORD old[kRS];
    for (int i = 0; i < kRS; ++i) d->GetRenderState(rs[i], &old[i]);
    IDirect3DVertexShader9* vs = nullptr;
    IDirect3DPixelShader9* psh = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    IDirect3DVertexBuffer9* vb = nullptr;
    UINT vbOff = 0, vbStride = 0;
    d->GetVertexShader(&vs);
    d->GetPixelShader(&psh);
    d->GetVertexDeclaration(&decl);
    d->GetStreamSource(0, &vb, &vbOff, &vbStride);
    static const DWORD set[kRS] = {D3DZB_TRUE, D3DCMP_LESSEQUAL, FALSE, 0, FALSE, FALSE, FALSE, D3DCULL_NONE, FALSE,
                                   FALSE, 0};
    for (int i = 0; i < kRS; ++i) d->SetRenderState(rs[i], set[i]);
    d->SetVertexShader(nullptr);
    d->SetPixelShader(nullptr);
    d->SetFVF(D3DFVF_XYZRHW);
    for (Track& tr : g_tracks) {
        if (!tr.used || now - tr.lineMs >= kStaleMs || tr.d0 <= 0) continue;
        ProbeSet& ps = tr.probe[eye];
        // Distances: coarse steps from just past the ring to far away, fine steps around the last surface.
        float dist[kProbes];
        const float nearD = tr.d0 * 1.05f, farD = 80.0f;
        for (int i = 0; i < kCoarse; ++i) dist[i] = nearD * std::pow(farD / nearD, i / float(kCoarse - 1));
        const float c = tr.surface > nearD && now - tr.surfaceMs < 300 ? tr.surface : 0;
        for (int i = 0; i < kFine; ++i) dist[kCoarse + i] = c > 0 ? c * (0.85f + 0.3f * i / float(kFine - 1)) : 0;
        for (int i = 0; i < kProbes; ++i) {
            ps.issued[i] = false;
            if (dist[i] <= 0) continue;
            float p[3];
            for (int k = 0; k < 3; ++k) p[k] = tr.lineC[k] + tr.lineDir[k] * dist[i];
            float clip[4];
            for (int r = 0; r < 4; ++r)
                clip[r] = g_eyeVP[r] * p[0] + g_eyeVP[4 + r] * p[1] + g_eyeVP[8 + r] * p[2] + g_eyeVP[12 + r];
            if (clip[3] <= 1e-4f) continue;
            const float nx = clip[0] / clip[3], ny = clip[1] / clip[3], nz = clip[2] / clip[3];
            if (nx < -1 || nx > 1 || ny < -1 || ny > 1 || nz < 0 || nz > 1) continue;
            const float sx = vp.X + (nx + 1) * 0.5f * vp.Width, sy = vp.Y + (1 - ny) * 0.5f * vp.Height;
            const float z = vp.MinZ + nz * (vp.MaxZ - vp.MinZ), rhw = 1.0f / clip[3];
            const float h = 2.0f;
            const float quad[4][4] = {{sx - h, sy - h, z, rhw}, {sx + h, sy - h, z, rhw}, {sx - h, sy + h, z, rhw},
                                      {sx + h, sy + h, z, rhw}};
            ps.q[i]->Issue(D3DISSUE_BEGIN);
            d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
            ps.q[i]->Issue(D3DISSUE_END);
            ps.dist[i] = dist[i];
            ps.issued[i] = true;
        }
    }
    for (int i = 0; i < kRS; ++i) d->SetRenderState(rs[i], old[i]);
    d->SetVertexDeclaration(decl);
    d->SetVertexShader(vs);
    d->SetPixelShader(psh);
    d->SetStreamSource(0, vb, vbOff, vbStride);
    if (swap) d->SetRenderTarget(0, rt), d->SetDepthStencilSurface(ds);
    d->SetViewport(&oldVP);
    if (rt) rt->Release();
    if (ds) ds->Release();
    if (vs) vs->Release();
    if (psh) psh->Release();
    if (decl) decl->Release();
    if (vb) vb->Release();
}

// A world matrix as the game sets it (rows: axes, place), turned into g_orig's layout and back.
void Turn(const float in[16], float out[12]) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c) out[r * 4 + c] = in[c * 4 + r];
}
// A view matrix as the game sets it (place * v) into axes in the world with the translation last.
void ViewRows(const float v[16], float out[12]) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c) out[r * 4 + c] = v[c * 4 + r];
}

bool Followed() {
    const double now = NowMs();
    for (const Track& t : g_tracks)
        if (t.used && t.spins >= 2 && now - t.ms < kStaleMs) return true;
    return false;
}

}  // namespace

void BeforeSceneDraw(IDirect3DDevice9* d) {
    if (g_haveVP || !g_stereo) return;
    float c[32];
    if (FAILED(d->GetVertexShaderConstantF(kViewProjReg, c, 8))) return;
    const float* v = c + 16;
    if (std::fabs(c[3]) + std::fabs(c[7]) + std::fabs(c[11]) < 0.5f || v[3] != 0.0f || v[15] != 1.0f) return;  // flat drawing
    float eye[16], pos[3];
    tabletop::LastView(eye);
    for (int j = 0; j < 3; ++j) pos[j] = -(v[12] * v[4 * j] + v[13] * v[4 * j + 1] + v[14] * v[4 * j + 2]);
    const float dx = pos[0] - eye[12], dy = pos[1] - eye[13], dz = pos[2] - eye[14];
    if (dx * dx + dy * dy + dz * dz > 1.0f || v[2] * eye[8] + v[6] * eye[9] + v[10] * eye[10] < 0.7f || v[5] <= 0.0f) return;  // another camera
    IDirect3DSurface9 *rt = nullptr, *ds = nullptr;
    d->GetRenderTarget(0, &rt);
    d->GetDepthStencilSurface(&ds);
    if (rt && ds) {
        D3DSURFACE_DESC a{}, b{};
        rt->GetDesc(&a), ds->GetDesc(&b);
        if (DebugLine()) LOG_I("target_ring debug: scene drawn into %ux%u format %d (x%d), depth %ux%u format %d", a.Width, a.Height, a.Format, a.MultiSampleType, b.Width, b.Height, b.Format);
        g_sceneRT = rt, g_sceneDS = ds;
        memcpy(g_eyeVP, c, sizeof(g_eyeVP));
        memcpy(g_eyeV, v, sizeof(g_eyeV));
        ViewRows(v, g_view);
        g_haveVP = true;
    }
    if (rt) rt->Release();
    if (ds) ds->Release();
}

void BeforeFinalFilter(IDirect3DDevice9* d) {
    if (g_probed || !g_stereo || !g_haveVP || g_probesOff) return;
    g_probed = true;
    const int eye = tabletop::FrameEye();
    if (eye == 0 || eye == 1) IssueProbes(d, eye);
}

bool IsRing(IDirect3DDevice9* d, UINT primitives) {
    if (!g_on || primitives != kRingTriangles) return false;
    const int eye = tabletop::FrameEye();
    if (eye < 0 || eye > 1) return false;
    float w[16], c[32];
    if (FAILED(d->GetVertexShaderConstantF(kWorldReg, w, 4)) || FAILED(d->GetVertexShaderConstantF(kViewProjReg, c, 8))) return false;
    const float* view = c + 16;
    if (view[15] != 1.0f || w[15] != 1.0f) return false;
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) g_game[r * 4 + k] = view[k * 4 + r];
        g_game[r * 4 + 3] = 0.0f;
        g_game[12 + r] = -(view[12] * view[4 * r] + view[13] * view[4 * r + 1] + view[14] * view[4 * r + 2]);
    }
    g_game[15] = 1.0f;
    Turn(w, g_orig);
    UpdateRef();
    float v[3];
    ToView(g_orig, v);
    const float spin = Spin(g_orig), scale = Scale(g_orig);
    if (v[2] < kNear || v[2] > kFar || scale < kMinScale || scale > kMaxScale) return false;
    float clip[4];
    for (int k = 0; k < 4; ++k) clip[k] = w[12] * c[k] + w[13] * c[4 + k] + w[14] * c[8 + k] + c[12 + k];
    if (clip[3] < 1e-3f) return false;
    g_ndc[0] = clip[0] / clip[3], g_ndc[1] = clip[1] / clip[3];
    const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    const float dir[3] = {v[0] / len, v[1] / len, v[2] / len};
    bool spinning = false;
    for (int i = 0; i < g_prevN && !spinning; ++i)
        spinning = Similar(g_prev[i], spin, scale, dir, kMaxStep) && AngleStep(spin, g_prev[i].spin) >= kMinStep;
    if (g_curN < kCands) g_cur[g_curN++] = Cand{spin, scale, {dir[0], dir[1], dir[2]}};
    const double now = NowMs();
    Track* tr = MatchTrack(spin, scale, dir, now, spinning);
    const bool ring = tr && tr->spins >= kSpinFrames;
    if (tr && DebugLine())
        LOG_I("target_ring debug: square eye %d view %.3f %.3f %.3f scale %.3f spin %.1f%s screen %.4f %.4f -> %s", eye, v[0], v[1], v[2],
              scale, spin, spinning ? " (turned)" : "", g_ndc[0], g_ndc[1], ring ? "ring" : "watching");
    if (!ring) {
        ++g_still;
        return false;
    }
    if (!g_haveVP || !Place(*tr, eye, now)) {
        ++g_missed;
        return false;
    }
    ++g_moved;
    return true;
}

void SetEye(IDirect3DDevice9* d, Saved& old) {
    d->GetVertexShaderConstantF(0, old.camera, 9);
    d->GetVertexShaderConstantF(kWorldReg, old.world, 4);
    d->GetRenderState(D3DRS_ZENABLE, &old.z);
    float w[16] = {}, cam[4] = {0, 0, 0, 1};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c) w[c * 4 + r] = g_fixed[r * 4 + c];
    w[15] = 1.0f;
    CameraPos(cam);
    d->SetVertexShaderConstantF(kViewProjReg, g_eyeVP, 4);
    d->SetVertexShaderConstantF(kViewReg, g_eyeV, 4);
    d->SetVertexShaderConstantF(8, cam, 1);
    d->SetVertexShaderConstantF(kWorldReg, w, 4);
    d->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);  // never hidden, as in the flat game
}

void Restore(IDirect3DDevice9* d, const Saved& old) {
    d->SetVertexShaderConstantF(0, old.camera, 9);
    d->SetVertexShaderConstantF(kWorldReg, old.world, 4);
    d->SetRenderState(D3DRS_ZENABLE, old.z);
}

void OnPresent() {
    const bool log = live_config::Get()->GetBool("dev.ring_log");
    if (log && !g_debugOn) g_debugLines = 0;
    g_debugOn = log;
    g_on = live_config::Get()->GetBool("render.target_ring_depth") && tabletop::Active();
    g_haveVP = g_probed = false;
    g_sceneRT = g_sceneDS = nullptr;
    ++g_frame;
    memcpy(g_prev, g_cur, sizeof(Cand) * g_curN);
    g_prevN = g_curN;
    g_curN = 0;
    g_stereo = g_on && Followed();
    const DWORD now = GetTickCount();
    if ((g_moved || g_missed) && now - g_lastLog > 10000) {
        g_lastLog = now;
        LOG_I("target_ring: aiming marks drawn at their target %u time(s) (last: %.2f -> %.2f), %u time(s) left as the game "
              "drew them (no depth yet), %u flat square(s) not turning (left alone); depth probes found a surface "
              "%u of %u time(s)",
              g_moved, g_lastFrom, g_lastTo, g_missed, g_still, g_probeHits, g_probeRounds);
        g_moved = g_missed = g_still = 0;
        g_probeHits = g_probeRounds = 0;
    }
}

}  // namespace lhobvr::target_ring
