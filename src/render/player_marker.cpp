#include "render/player_marker.h"

#include <set>
#include <tuple>

#include "core/config.h"
#include "core/shader_scan.h"
#include "diagnostics/log.h"

namespace lhobvr::player_marker {
namespace {
std::set<IDirect3DPixelShader9*> g_shaders;
bool g_current = false, g_hide = false;

// Each colour and size painted this way, once: only the ring is known to be.
void Note(IDirect3DDevice9* dev) {
    static std::set<std::tuple<int, int, int, int>> s_told;
    float c[4][4];
    if (s_told.size() >= 24 || FAILED(dev->GetPixelShaderConstantF(110, c[0], 4))) return;
    const float size = c[1][3] > 1e-4f ? 1.0f / c[1][3] : 0.0f;
    if (!s_told.insert({static_cast<int>(c[3][0] * 20), static_cast<int>(c[3][1] * 20), static_cast<int>(c[3][2] * 20), static_cast<int>(size * 10)}).second) return;
    LOG_I("player_marker: ground mark, colour %.2f %.2f %.2f, radius %.2f (%s)", c[3][0], c[3][1], c[3][2], size, g_hide ? "left out" : "drawn");
}
}  // namespace

void NotePixelShader(const DWORD* code, IDirect3DPixelShader9* ps) {
    if (!code || !ps) return;
    const auto* t = reinterpret_cast<const uint32_t*>(code);
    const size_t n = shader_scan::Length(t);
    if (shader_scan::HasName(t, n, "blobShadow_tex") && shader_scan::HasName(t, n, "g_BlobShadows_FS")) {
        g_shaders.insert(ps);
        LOG_I("player_marker: ground mark shader found");
    } else {
        g_shaders.erase(ps);  // the address may have belonged to an older shader
    }
}

void SetPixelShader(IDirect3DPixelShader9* ps) { g_current = !g_shaders.empty() && g_shaders.count(ps) != 0; }

bool Hidden(IDirect3DDevice9* dev) {
    if (!g_current) return false;
    Note(dev);
    return g_hide;
}

void OnPresent() { g_hide = live_config::Get()->GetBool("hud.hide_player_marker"); }

}  // namespace lhobvr::player_marker
