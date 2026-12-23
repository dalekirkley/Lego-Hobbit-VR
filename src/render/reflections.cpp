#include "render/reflections.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>

#include "core/config.h"
#include "core/entry.h"
#include "core/shader_scan.h"
#include "diagnostics/log.h"
#include "render/camera_hook.h"
#include "render/tabletop.h"

namespace lhobvr::reflections {
namespace {

constexpr UINT kViewReg = 4;  // vs_view (c4..c7), the same registers in all the game's scene shaders
std::unordered_map<IDirect3DPixelShader9*, shader_scan::Shift> g_mirrors;
shader_scan::Shift g_current = shader_scan::Shift::None;
bool g_on = false;
float g_offset[4] = {};     // the eye camera's: (eye - game camera) along its own axes
float g_disagree = 0.0f;    // most the surfaces' own value differed from it (should stay ~0)
std::vector<uint32_t> g_buf;
float g_eye[3] = {}, g_game[3] = {};

// Developer tool (dev.dump_shaders): which shader draws a surface? Saves the
// compiled shaders to lhobvr_shaders\\, lists the pairs of one frame on the trigger
// file lhobvr_pslist; dev.hide_shader = n leaves out what pixel shader n draws.
bool g_dump = false, g_list = false;
int g_hide = 0, g_ps = 0, g_vs = 0;
std::unordered_map<void*, int> g_ids;
std::map<std::pair<int, int>, int> g_pairs;
void Save(char kind, unsigned id, void* shader, const DWORD* code) {
    if (!g_dump) return;
    g_ids[shader] = static_cast<int>(id);
    const size_t n = shader_scan::Length(reinterpret_cast<const uint32_t*>(code));
    const std::wstring dir = entry::ModDir() + L"\\lhobvr_shaders";
    CreateDirectoryW(dir.c_str(), nullptr);
    wchar_t name[32];
    swprintf_s(name, L"\\%c%04u.bin", kind, id);
    FILE* f = nullptr;
    if (_wfopen_s(&f, (dir + name).c_str(), L"wb") == 0 && f) {
        fwrite(code, 4, n, f);
        fclose(f);
    }
}
void Tool() {
    if (g_list) {
        g_list = false;
        for (const auto& [k, n] : g_pairs) LOG_I("reflections: pair p%04d v%04d x%d", k.first, k.second, n);
        LOG_I("reflections: pairs listed");
        g_pairs.clear();
    }
    static DWORD s_tick = 0;
    if (GetTickCount() - s_tick < 500) return;
    s_tick = GetTickCount();
    const std::wstring trig = entry::ModDir() + L"\\lhobvr_pslist";
    if (GetFileAttributesW(trig.c_str()) != INVALID_FILE_ATTRIBUTES) DeleteFileW(trig.c_str()), g_list = true;
}

unsigned g_mirrorDraws = 0;  // render.water_mirror_camera at work
float g_mirrorOff = 0.0f;
unsigned g_swaps = 0, g_frames = 0, g_seen = 0, g_seenVS = 0;

}  // namespace

void NoteVertexShader(const DWORD* code, IDirect3DVertexShader9* vs) {
    if (!code || !vs) return;
    static const bool dump = g_dump = live_config::Get()->GetBool("dev.dump_shaders");
    (void)dump;
    Save('v', ++g_seenVS, vs, code);
}

const DWORD* Rewrite(const DWORD* code, std::vector<uint32_t>& buf) {
    static const bool want = live_config::Get()->GetBool("render.steady_reflections");  // off at the start: nothing is changed
    if (!code || !want || shader_scan::ShiftViewer(reinterpret_cast<const uint32_t*>(code), buf) == shader_scan::Shift::None) return code;
    return reinterpret_cast<const DWORD*>(buf.data());
}

void NotePixelShader(const DWORD* code, IDirect3DPixelShader9* ps, bool changed) {
    if (!code || !ps) return;
    g_mirrors.erase(ps);  // the address may have belonged to an older shader
    if (changed) g_mirrors[ps] = shader_scan::ShiftViewer(reinterpret_cast<const uint32_t*>(code), g_buf);
    Save('p', ++g_seen, ps, code);
}

void SetVertexShader(IDirect3DVertexShader9* vs) {
    if (g_dump) g_vs = g_ids[vs];
}

void SetPixelShader(IDirect3DPixelShader9* ps) {
    const auto it = g_mirrors.find(ps);
    g_current = it == g_mirrors.end() ? shader_scan::Shift::None : it->second;
    if (g_dump) g_ps = g_ids[ps];
}

bool Hidden() {
    if (!g_dump) return false;
    if (g_list) ++g_pairs[{g_ps, g_vs}];
    return g_hide && g_hide == g_ps;
}

void OnPresent() {
    float eye[16], game[16];
    if (g_dump) Tool(), g_hide = live_config::Get()->GetInt("dev.hide_shader");
    g_on = live_config::Get()->GetBool("render.steady_reflections") && tabletop::Active() && camera_hook::MainCameraWorld(game);
    if (g_on) {
        tabletop::LastView(eye);
        std::memcpy(g_eye, eye + 12, sizeof(g_eye));
        std::memcpy(g_game, game + 12, sizeof(g_game));
        for (int i = 0; i < 3; ++i)
            g_offset[i] = (g_eye[0] - g_game[0]) * eye[4 * i] + (g_eye[1] - g_game[1]) * eye[4 * i + 1] + (g_eye[2] - g_game[2]) * eye[4 * i + 2];
    }
    if (++g_frames % 1440 == 0 && g_swaps) {
        LOG_I("reflections: %u mirroring surfaces kept steady in the last 1440 frames (%zu of %u pixel shaders changed; camera check %.3f)",
              g_swaps, g_mirrors.size(), g_seen, g_disagree);
        g_swaps = 0, g_disagree = 0.0f;
        if (g_mirrorDraws)
            LOG_I("reflections: %u of them in the picture still water mirrors; its camera was at most %.2f from below the eye", g_mirrorDraws, g_mirrorOff);
        g_mirrorDraws = 0, g_mirrorOff = 0.0f;
    }
}

void BeforeDraw(IDirect3DDevice9* dev) {
    if (g_current == shader_scan::Shift::None) return;
    if (g_current == shader_scan::Shift::Light) {  // drawn over the whole picture: no camera of its own
        const float none[4] = {};
        dev->SetPixelShaderConstantF(shader_scan::kOffsetConst, g_on ? g_offset : none, 1);
        return;
    }
    float offset[4] = {};  // none: exactly the game's own picture
    float v[16];           // rows: place * v = place relative to the viewer
    if (g_on && SUCCEEDED(dev->GetVertexShaderConstantF(kViewReg, v, 4))) {
        bool eyeView = true;
        // drawn from below the eye for still water: then the game camera's place below too
        float gameY = g_game[1];
        {
            float e[3];
            for (int j = 0; j < 3; ++j) e[j] = -(v[12] * v[4 * j] + v[13] * v[4 * j + 1] + v[14] * v[4 * j + 2]);
            const float side = std::hypot(e[0] - g_eye[0], e[2] - g_eye[2]);
            if (v[5] < 0.0f && side < 5.0f) ++g_mirrorDraws, g_mirrorOff = (std::max)(g_mirrorOff, side);  // turned over
            if (e[1] < g_eye[1] - 0.05f && side < 1.0f && v[5] < 0.0f) gameY = e[1] + g_eye[1] - g_game[1];
        }
        for (int i = 0; i < 3; ++i) {
            const float eyeY = gameY == g_game[1] ? g_eye[1] : gameY + g_game[1] - g_eye[1];
            const float eye = g_eye[0] * v[i] + eyeY * v[4 + i] + g_eye[2] * v[8 + i] + v[12 + i];
            // Another camera (surround picture, HUD icon) is far off. While the character
            // walks the eye's own camera is up to ~0.2 away: it starts from a newer place
            // of the game camera than the one known here.
            if (!(std::fabs(eye) < 5.0f)) eyeView = false;
            offset[i] = -(g_game[0] * v[i] + gameY * v[4 + i] + g_game[2] * v[8 + i]) - v[12 + i];
        }
        if (eyeView) {
            ++g_swaps;
            for (int i = 0; i < 3 && gameY == g_game[1]; ++i) g_disagree = (std::max)(g_disagree, std::fabs(offset[i] - g_offset[i]));
        } else {
            offset[0] = offset[1] = offset[2] = 0.0f;
        }
    }
    dev->SetPixelShaderConstantF(shader_scan::kOffsetConst, offset, 1);
}

}  // namespace lhobvr::reflections
