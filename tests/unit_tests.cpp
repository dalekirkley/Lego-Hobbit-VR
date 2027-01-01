#include "input/vr_gamepad.h"
#undef near  // windows.h macros
#undef far
// Unit checks for pure logic: config parsing/validation and hashing.
// Run: build\bin\Release\unit_tests.exe  (exit code 0 = all passed)
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/fake_cloud.h"
#include "core/version_check.h"
#include "input/press_script.h"
#include "core/pcconfig.h"
#include "core/project.h"
#include "core/table_math.h"
#include "render/lens_table.h"
#include "render/world_icons.h"
#include "render/view_math.h"
#include "render/camera_hook.h"
#include "schema_gen.h"
#include "core/camp_scene.h"
#include "render/cinema_bars.h"
#include "core/map_travel.h"
#include "core/shader_names.h"
#include "core/shader_scan.h"
#include "core/settle.h"
#include "reserve_keeper.h"
#include "loss_trace.h"
#include <algorithm>
#include <thread>
#include <chrono>
#include <atomic>
#include "pair_pace.h"
#include "side_poll.h"

static int g_failed = 0, g_passed = 0;
#define CHECK(cond)                                                    \
    do {                                                               \
        if (cond) ++g_passed;                                          \
        else { ++g_failed; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

using namespace lhobvr;
constexpr size_t N = sizeof(kSchema) / sizeof(kSchema[0]);

// A fixed table, so these checks do not depend on which settings a stage has.
constexpr SettingDef kTest[] = {
    {"test.flag", SettingType::Bool, "true", 0, 0, nullptr},
    {"test.size", SettingType::Float, "0.1", -0.5, 1.0, nullptr},
    {"test.count", SettingType::Int, "3", 0, 10, nullptr},
    {"test.hand", SettingType::Enum, "left", 0, 0, "left|right"},
};

static Config P(const std::string& text, std::vector<std::string>* w = nullptr) {
    std::vector<std::string> tmp;
    return Config::Parse(text, kTest, 4, w ? *w : tmp);
}

int main() {
    // Defaults come from schema.json, and only settings of built stages are in it
    {
        Config c = Config::Defaults(kSchema, N);
        CHECK(c.All().size() == N);
        CHECK(c.GetBool("features.vr_enabled") == true);
        CHECK(c.GetBool("core.allow_unknown_exe") == false);
        CHECK(c.GetBool("dev.test_profile") == false);
        CHECK(c.GetBool("dev.input_inject") == false);
        CHECK(c.GetBool("render.no_vsync") == false);
        CHECK(c.All().count("cutscene.screen") == 0);
    }
    // Valid values parse; case, spacing, comments, BOM and sections tolerated
    {
        std::vector<std::string> w;
        Config c = P("\xEF\xBB\xBF# comment\n[Section]\nTest.FLAG = Off ; inline\ntest.hand=RIGHT\ntest.size = 0.5\n", &w);
        CHECK(w.empty());
        CHECK(c.GetBool("test.flag") == false);
        CHECK(c.GetString("test.hand") == "right");
        CHECK(c.GetFloat("test.size") == 0.5);
        CHECK(c.GetInt("test.count") == 3);
    }
    // Bad values -> default + one warning each, never a crash
    {
        std::vector<std::string> w;
        Config c = P("test.size = 7\ntest.hand = middle\ntest.flag = maybe\ntest.count = 2.5\nno_equals_here\nmystery.key = 1\n", &w);
        CHECK(w.size() == 6);
        CHECK(c.All() == Config::Defaults(kTest, 4).All());
    }
    // Range edges are inclusive
    {
        std::vector<std::string> w;
        Config c = P("test.size = -0.5\ntest.count = 10\n", &w);
        CHECK(w.empty());
        CHECK(c.GetFloat("test.size") == -0.5);
        CHECK(c.GetInt("test.count") == 10);
    }
    // Default ini text round-trips with no warnings
    {
        std::vector<std::string> w;
        Config c = Config::Parse(Config::DefaultIniText(kSchema, N), kSchema, N, w);
        CHECK(w.empty());
        CHECK(c.All() == Config::Defaults(kSchema, N).All());
    }
    // Stand-in cloud storage: what is written comes back, nothing leaves its folder
    {
        const auto dir = std::filesystem::temp_directory_path() / "lhobvr-unit-cloud";
        std::filesystem::remove_all(dir);
        FakeCloud c(dir.string());
        char buf[8] = {};
        int32_t size = -1;
        CHECK(c.GetFileCount() == 0);
        CHECK(!c.FileExists("SavedGames/Slot1/a.dat"));
        CHECK(c.FileWrite("SavedGames/Slot1/a.dat", "hello", 5));
        CHECK(c.FileExists("savedgames\\slot1\\a.dat"));
        CHECK(c.GetFileSize("SavedGames/Slot1/a.dat") == 5);
        CHECK(c.FileRead("SavedGames/Slot1/a.dat", buf, 8) == 5 && strcmp(buf, "hello") == 0);
        CHECK(c.GetFileTimestamp("SavedGames/Slot1/a.dat") > 1700000000);
        CHECK(strcmp(c.GetFileNameAndSize(0, &size), "savedgames/slot1/a.dat") == 0 && size == 5);
        CHECK(!c.FileWrite("../escape.dat", "x", 1));
        CHECK(!c.FileWrite("C:/escape.dat", "x", 1));
        CHECK(c.FileDelete("SavedGames/Slot1/a.dat") && c.GetFileCount() == 0);
        std::filesystem::remove_all(dir);
    }
    // Button scripts (developer tests)
    {
        std::vector<press::Step> s;
        std::string err;
        CHECK(press::Parse("a wait:1000 start+b:400 lup:50", s, err));
        CHECK(press::ButtonsAt(s, 0) == press::ButtonMask("a"));
        CHECK(press::ButtonsAt(s, press::kDefaultHoldMs + 10) == 0);
        CHECK(press::ButtonsAt(s, press::TotalMs(s)) == 0);
        CHECK(!press::Parse("jump", s, err));
        CHECK(press::Parse("y:900~ y+lup:300 a~ b", s, err) && s.size() == 6 && press::TotalMs(s) == 900 + 300 + 2 * press::kGapMs + 2 * press::kDefaultHoldMs);
        CHECK(press::ButtonsAt(s, 900) == (press::ButtonMask("y") | press::kStickUp));
        CHECK(!press::Parse("wait", s, err));
    }
    // HUD camera rule (camera hook): unrotated and near the origin = HUD
    {
        float hud[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.5f, -1.0f, 1.0f, 1};
        float far[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 30, 5, -12, 1};
        float turned[16] = {0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0.5f, 0, 0, 1};
        CHECK(camera_hook::IsHudCamera(hud));
        CHECK(!camera_hook::IsHudCamera(far));
        CHECK(!camera_hook::IsHudCamera(turned));
    }
    // Projection into the picture (point marker, table view)
    {
        const float cam[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};  // at origin, looking +Z
        const float ahead[3] = {0, 0, 5}, right[3] = {5, 0, 5}, behind[3] = {0, 0, -1};
        float x = 9, y = 9;
        CHECK(project::ToPicture(cam, 1.5707964f, 0.5625f, ahead, x, y) && std::fabs(x) < 1e-5f && std::fabs(y) < 1e-5f);
        // 45 degrees right with a 90-degree vertical view at 16:9: x = 1 / (1/0.5625) = 0.5625
        CHECK(project::ToPicture(cam, 1.5707964f, 0.5625f, right, x, y) && std::fabs(x - 0.5625f) < 1e-4f);
        CHECK(!project::ToPicture(cam, 1.5707964f, 0.5625f, behind, x, y));
    }
    // Stage 2: the game's settings file - VR values in, the player's own back out
    {
        std::string t = "ScreenWidth                   1920\r\nDoFEnabled                    1\r\nAllowRenderThread             1\r\n";
        std::map<std::string, std::string> orig;
        auto ch = pcconfig::Apply(t, {{"ScreenWidth", "3936", true}, {"DoFEnabled", "0", true}, {"AllowRenderThread", "0", false}}, orig);
        std::string v;
        CHECK(ch.size() == 2 && pcconfig::Get(t, "ScreenWidth", v) && v == "3936");
        CHECK(pcconfig::Get(t, "DoFEnabled", v) && v == "0" && orig["DoFEnabled"] == "1" && orig["ScreenWidth"] == "1920");
        CHECK(pcconfig::Get(t, "AllowRenderThread", v) && v == "1");  // flag off: left as the player had it
        CHECK(t.find("ScreenWidth                   3936\r\n") != std::string::npos);  // padding and line ending kept
        ch = pcconfig::Apply(t, {{"ScreenWidth", "3936", false}, {"DoFEnabled", "0", false}}, orig);  // mod off
        CHECK(pcconfig::Get(t, "ScreenWidth", v) && v == "1920" && pcconfig::Get(t, "DoFEnabled", v) && v == "1" && orig.empty());
    }
    // Stage 2: the headset lens from an OpenXR field of view (symmetric)
    {
        float fov = 0, hw = 0;
        CHECK(table::LensFromFov(-0.8f, 0.8f, 0.9f, -0.9f, fov, hw) && std::fabs(fov - 1.8f) < 1e-5f &&
              std::fabs(hw - std::tan(0.9f) / std::tan(0.8f)) < 1e-5f);
        CHECK(!table::LensFromFov(0, 0, 0, 0, fov, hw));
    }
    // Stage 2: game-camera view - the head where it was recentred sits exactly
    // at the game camera, facing its heading; 6.4 cm to the right in the room
    // = 0.064 units to the camera's right at world scale 1; looking up stays up
    {
        float ident[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        const table::RoomTable ref = table::PlaceTable({0.2f, 1.2f, -0.3f}, ident, 0.0f, 0.0f);
        CHECK(std::fabs(ref.center.x - 0.2f) < 1e-6f && std::fabs(ref.yaw) < 1e-6f);
        const float yaw = 1.0f;  // game camera heading
        float game[16];
        table::CameraWorld(game, yaw, 0.3f, {10.0f, 2.0f, 5.0f});
        float eye[16];
        table::EyeCamera(eye, {game[12], game[13], game[14]}, table::YawOf(game), 1.0f, ref, {0.2f, 1.2f, -0.3f}, ident);
        CHECK(std::fabs(eye[12] - 10.0f) < 1e-5f && std::fabs(eye[13] - 2.0f) < 1e-5f && std::fabs(eye[14] - 5.0f) < 1e-5f);
        CHECK(std::fabs(eye[8] - std::sin(yaw)) < 1e-5f && std::fabs(eye[9]) < 1e-6f && std::fabs(eye[10] - std::cos(yaw)) < 1e-5f);  // level horizon
        table::EyeCamera(eye, {game[12], game[13], game[14]}, table::YawOf(game), 1.0f, ref, {0.264f, 1.2f, -0.3f}, ident);
        const float dx = eye[12] - 10.0f, dz = eye[14] - 5.0f;
        CHECK(std::fabs(dx - 0.064f * std::cos(yaw)) < 1e-5f && std::fabs(dz + 0.064f * std::sin(yaw)) < 1e-5f);
        table::EyeCamera(eye, {game[12], game[13], game[14]}, table::YawOf(game), 2.0f, ref, {0.264f, 1.2f, -0.3f}, ident);
        CHECK(std::fabs(std::sqrt((eye[12] - 10) * (eye[12] - 10) + (eye[14] - 5) * (eye[14] - 5)) - 0.032f) < 1e-5f);  // world_scale 2: half
    }
    // BUG-025: the view's dark top/bottom edges stay level when the head turns
    // (same sums as the host's shader, patch 0020; the camera looks 15 degrees down)
    {
        float game[16], lev[16], q[4];
        table::CameraWorld(game, 0.7f, 0.262f, {1, 2, 3});
        const float pitch = table::PitchOf(game);
        CHECK(std::fabs(std::fabs(pitch) - 0.262f) < 1e-3f);
        table::LevelCamera(game, lev);
        CHECK(std::fabs(table::YawOf(lev) - 0.7f) < 1e-4f && std::fabs(table::PitchOf(lev)) < 1e-4f);
        auto height = [&](const float* cam, float x, float y, bool level) {
            const table::Vec3 g = table::RotateByQuat(cam, {x, y, 1.0f});
            return level ? std::tan(std::atan2(g.y, std::sqrt(g.x * g.x + g.z * g.z)) - pitch) : g.y / g.z;
        };
        float head[16];
        table::CameraWorld(head, 0.7f + 0.52f, 0.0f, {1, 2, 3});  // head level, turned 30 degrees
        table::RelativeQuat(head, lev, q);
        CHECK(std::fabs(height(q, -0.5f, 0.6f, true) - height(q, 0.5f, 0.6f, true)) < 1e-3f);
        table::RelativeQuat(head, game, q);  // the old way: clearly lopsided
        CHECK(std::fabs(height(q, -0.5f, 0.6f, false) - height(q, 0.5f, 0.6f, false)) > 0.2f);
        table::RelativeQuat(game, lev, q);  // looking where the game looks: the same window as before
        CHECK(std::fabs(height(q, 0.0f, 0.5f, true) - 0.5f) < 1e-3f);
    }
    // Stage 2: another pass's camera keeps its offset from the main camera
    {
        float a[16], b[16], inv[16], rel[16], out[16];
        table::CameraWorld(a, 0.5f, 0.0f, {1, 2, 3});
        table::CameraWorld(b, 0.5f, 0.0f, {1, 2.5f, 3});  // same camera 0.5 higher
        float eye[16];
        table::CameraWorld(eye, -0.2f, 0.1f, {7, 1, -4});
        InvertRigid(inv, a);
        MatMul(rel, b, inv);
        MatMul(out, rel, eye);
        CHECK(std::fabs(out[12] - (7 + 0.5f * eye[4])) < 1e-4f && std::fabs(out[13] - (1 + 0.5f * eye[5])) < 1e-4f);
    }
    // SHA-256 known-answer test ("abc")
    CHECK(Sha256Bytes("abc", 3) == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
    // Known build table
    CHECK(FindKnownBuild("072E25E2C0BE8619D92ACD4AE14319164D2EE1CDB1425A295EC2E0F6E2F5C998") != nullptr);
    CHECK(FindKnownBuild("00") == nullptr);

    {   // Stage 3: VR controllers -> virtual gamepad
        using namespace lhobvr::vr_gamepad;
        const auto close = [](float x, float y) { return std::fabs(x - y) < 1e-3f; };
        FearVrInputState s{};
        s.moveX = 1.0f; s.moveY = -0.5f; s.turnX = -1.0f;
        s.buttons = FEARVR_IB_RIGHT_PRIMARY | FEARVR_IB_LEFT_SECONDARY | FEARVR_IB_LEFT_MENU;
        s.trigger[FEARVR_HAND_RIGHT] = 1.0f;
        s.squeeze[FEARVR_HAND_LEFT] = 0.9f;
        XINPUT_GAMEPAD p = Map(s, false);  // right-handed: as a gamepad
        CHECK(p.sThumbLX == 32767 && p.sThumbLY == -16384 && p.sThumbRX == -32767);
        CHECK(p.wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_LEFT_SHOULDER));
        CHECK(p.bRightTrigger == 255 && p.bLeftTrigger == 0);
        p = Map(s, true);  // left-handed: every binding mirrored
        CHECK(p.sThumbLX == -32767 && p.sThumbRX == 32767 && p.sThumbRY == -16384);
        CHECK(p.wButtons == (XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_RIGHT_SHOULDER));
        CHECK(p.bLeftTrigger == 255 && p.bRightTrigger == 0);
        XINPUT_GAMEPAD a{}, b{};
        a.wButtons = XINPUT_GAMEPAD_A; a.sThumbLX = 1000;
        b.wButtons = XINPUT_GAMEPAD_B; b.sThumbLX = -20000; b.bLeftTrigger = 9;
        const XINPUT_GAMEPAD m = Merge(a, b);
        CHECK(m.wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B) && m.sThumbLX == -20000 && m.bLeftTrigger == 9);
        float amp = 0;
        CHECK(RumbleHands(65535, 0, true, amp) == FEARVR_HAND_MASK_RIGHT && close(amp, 1.0f));
        CHECK(RumbleHands(0, 32768, false, amp) == FEARVR_HAND_MASK_RIGHT && amp > 0.49f && amp < 0.51f);
        CHECK(RumbleHands(0, 0, false, amp) == 0);
        // menu mode (input.menu_either_hand): off-hand face buttons act as A/B, either stick navigates
        p = Map(s, true, true);
        CHECK(p.wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_RIGHT_SHOULDER));
        CHECK(p.sThumbLX == 32767 && p.sThumbLY == -16384 && p.sThumbRX == 0 && p.sThumbRY == 0);
        {  // snapshot button: left grip + left stick click, never the recentre combo
            FearVrInputState n{};
            n.buttons = FEARVR_IB_LEFT_STICK;
            CHECK(!vr_gamepad::SnapshotHeld(n));
            n.squeeze[FEARVR_HAND_RIGHT] = 1.0f;
            CHECK(!vr_gamepad::SnapshotHeld(n));
            n.squeeze[FEARVR_HAND_LEFT] = 1.0f;
            CHECK(vr_gamepad::SnapshotHeld(n));
            n.buttons |= FEARVR_IB_RIGHT_STICK;
            CHECK(!vr_gamepad::SnapshotHeld(n));
        }
        FearVrInputState t{};
        t.buttons = FEARVR_IB_LEFT_PRIMARY;  // the left (dominant) lower button stays A
        CHECK(Map(t, true, true).wButtons == XINPUT_GAMEPAD_A && Map(t, true, false).wButtons == XINPUT_GAMEPAD_A);
        // Steam Frame controllers: labelled buttons, View = Back, Menu = Start
        FearVrInputState f{};
        f.flags = FEARVR_IF_VALID | FEARVR_IF_FOCUSED | FEARVR_IF_FRAME_PROFILE;
        f.moveX = 1.0f; f.turnY = 1.0f;
        f.buttons = FEARVR_IB_RIGHT_PRIMARY | FEARVR_IB_RIGHT_Y | FEARVR_IB_RIGHT_MENU | FEARVR_IB_LEFT_VIEW |
                    FEARVR_IB_LEFT_DPAD_DOWN | FEARVR_IB_LEFT_BUMPER;
        f.trigger[FEARVR_HAND_LEFT] = 1.0f;
        p = Map(f, false, true);  // right-handed: an Xbox pad
        CHECK(p.wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK |
                             XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_LEFT_SHOULDER));
        CHECK(p.sThumbLX == 32767 && p.sThumbRY == 32767 && p.bLeftTrigger == 255 && p.bRightTrigger == 0);
        p = Map(f, true, true);  // left-handed: sides swap, d-pad down = A, labels unchanged
        CHECK(p.wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK |
                             XINPUT_GAMEPAD_RIGHT_SHOULDER));
        CHECK(p.sThumbLY == 32767 && p.sThumbRX == 32767 && p.bRightTrigger == 255 && p.bLeftTrigger == 0);
        p = Map(f, true, true, true);  // input.left_stick_walks: left-handed, but the left stick still walks
        CHECK(p.sThumbLX == 32767 && p.sThumbRY == 32767 && p.bRightTrigger == 255);
        FearVrInputState g = f;
        g.flags = FEARVR_IF_VALID | FEARVR_IF_FOCUSED;  // generic controllers too
        g.buttons = 0;
        p = Map(g, true, false, true);
        CHECK(p.sThumbLX == 32767 && p.sThumbRY == 32767);
        f.buttons = FEARVR_IB_LEFT_DPAD_LEFT | FEARVR_IB_LEFT_DPAD_UP | FEARVR_IB_LEFT_DPAD_RIGHT;
        CHECK(Map(f, true).wButtons == (XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_B));
    }

    // vr.max_fps: which refreshes show a new pair
    {
        lhobvr::PairPace p;
        CHECK(p.RefreshesPerPair(60) == 1);  // rate not known yet
        p.NotePeriod(1e6 / 120.0);
        CHECK(p.RefreshesPerPair(60) == 2 && p.RefreshesPerPair(0) == 1 && p.RefreshesPerPair(40) == 3);
        p.NotePeriod(1e6 / 60.0);                                // SteamVR holding a slow program back
        CHECK(p.RefreshesPerPair(60) == 2);
        p.NotePeriod(1e6 / 72.0);                                // a new refresh rate
        CHECK(p.RefreshesPerPair(60) == 1);
        p.NotePeriod(1e6 / 90.0);
        CHECK(p.RefreshesPerPair(60) == 1);
        p.NotePeriod(1e6 / 144.0);
        CHECK(p.RefreshesPerPair(60) == 2);
    }

    // the turn clock against a SteamVR that answers late calls at once, for the first
    // refresh it can still make (seen on the Steam Frame, 2027-01-01)
    for (const double hz : {72.0, 90.0, 120.0, 144.0}) {
        for (int n = 2; n <= 4; ++n) {
            const double period = 1e9 / hz;
            lhobvr::TurnClock c;
            double now = 5e12;
            std::int64_t shown = 0;
            int wrong = 0;
            bool held = false;
            for (int i = 0; i < 2000; ++i) {
                // asked every refresh at first (answers wait for their moment), then every n
                const int want = i < 50 ? 1 : n;
                // its queue is full at first and runs empty later: names refreshes one nearer
                const double need = (i < 300 ? 2.05 : 1.05) * period;
                const double called = now;
                if (want == 1) now = (std::floor(now / period) + 1.0) * period + 0.02 * period;
                const double refresh = std::ceil((now + need) / period);
                const double wobble = ((i * 7919) % 13 - 6) * 50000.0;  // +-0.3 ms
                const std::int64_t display = static_cast<std::int64_t>(refresh * period + wobble);
                if (i > 50 && static_cast<int>((display - shown) / period + 0.5) != n) ++wrong;
                c.Answered(display, static_cast<std::int64_t>(called), static_cast<std::int64_t>(now), period, want, held);
                shown = display;
                now += i % 400 == 399 ? 60e6 : 4e6;  // the frame's own work, sometimes a hitch
                const double hold = c.HoldUs(i + 1 < 50 ? 1 : n, period, static_cast<std::int64_t>(now));
                held = hold > 300.0;
                if (held) now += hold * 1000.0 + ((i * 31) % 7) * 100000.0;  // sleeps up to 0.6 ms too long
            }
            CHECK(wrong <= 8);  // the change of speed, the queue running empty, the hitches
        }
    }

    // the same, with SteamVR's change from one refresh to the next anywhere against the beat, and now and then a sleep that is 0.7 ms too long:
    // a beat right at it must move away from it and then stay even
    for (int shift = 0; shift < 20; ++shift) {
        const double period = 1e9 / 120.0;
        lhobvr::TurnClock c;
        double now = 5e12;
        std::int64_t shown = 0;
        int wrong = 0, wrongLater = 0;
        bool held = false;
        for (int i = 0; i < 3000; ++i) {
            const int want = i < 50 ? 1 : 2;
            const double called = now;
            if (want == 1) now = (std::floor(now / period) + 1.0) * period + 0.02 * period;
            const double refresh = std::ceil((now + (i < 50 ? 1.05 : 1.05 + shift * 0.05) * period) / period);
            const std::int64_t display = static_cast<std::int64_t>(refresh * period + ((i * 7919) % 13 - 6) * 50000.0);
            if (i > 50 && static_cast<int>((display - shown) / period + 0.5) != 2) ++(i < 600 ? wrong : wrongLater);
            c.Answered(display, static_cast<std::int64_t>(called), static_cast<std::int64_t>(now), period, want, held);
            shown = display;
            now += 3e6;
            const double hold = c.HoldUs(i + 1 < 50 ? 1 : 2, period, static_cast<std::int64_t>(now));
            held = hold > 300.0;
            if (held) now += hold * 1000.0 + (i % 97 == 0 ? 700000.0 : (i % 3) * 20000.0);
        }
        if (wrongLater != 0) std::printf("turn clock, change at %.2f: %d wrong, later %d\n", shift * 0.05, wrong, wrongLater);
        CHECK(wrongLater == 0);
    }

    // vr.steady_fps: one even speed where the aimed one can't be kept
    {
        const double period = 1e6 / 120.0;
        lhobvr::SteadyPace s;
        for (int i = 0; i < 1000; ++i) s.Note((i % 10 == 0 ? 3 : 2) > 2 + s.Extra(), 14000.0, (1 + s.Extra()) * period);
        CHECK(s.Extra() == 0);  // a late one now and then changes nothing
        int i = 0;
        for (; i < 100 && s.Extra() == 0; ++i) s.Note((i % 2 ? 3 : 2) > 2 + s.Extra(), 19000.0, (1 + s.Extra()) * period);
        CHECK(s.Extra() == 1 && i < 40);  // the pulsing case: slower, but even, within a second
        for (i = 0; i < 2000; ++i) s.Note((3) > 2 + s.Extra(), 19000.0, (1 + s.Extra()) * period);
        CHECK(s.Extra() == 1);  // and it stays there while the work doesn't fit
        for (i = 0; i < 2000 && s.Extra() == 1; ++i) s.Note((3) > 2 + s.Extra(), 14000.0, (1 + s.Extra()) * period);
        CHECK(s.Extra() == 0 && i == 100);
        for (i = 0; i < 100 && s.Extra() == 0; ++i) s.Note((3) > 2 + s.Extra(), 19000.0, (1 + s.Extra()) * period);  // too early
        for (i = 0; i < 2000 && s.Extra() == 1; ++i) s.Note((3) > 2 + s.Extra(), 14000.0, (1 + s.Extra()) * period);
        CHECK(i == 200);  // the next try waits longer
    }

    // vr.loss_trace: the last 32 frames, oldest first; a late picture and a skipped display moment show
    {
        LossTrace t;
        const auto done = [](uint64_t id) -> int64_t { return id == 50 ? 0 : static_cast<int64_t>(id) * 13889 + 2000; };
        CHECK(t.Text(13889, done).empty());
        for (uint64_t id = 1; id <= 50; ++id) {
            FrameTrace f;
            f.id = id;
            f.startUs = static_cast<int64_t>(id) * 13889;
            f.submitUs = f.startUs + 500;
            f.displayUs = static_cast<int64_t>(id + (id >= 45 ? 1 : 0)) * 13889;
            f.inputUs = f.busyUs = id == 44 ? 15100 : 100;
            f.endUs = 13500;
            t.Add(f);
        }
        const std::string s = t.Text(13889, done);
        const auto count = [&s](const char* what) {
            int n = 0;
            for (size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + 1)) ++n;
            return n;
        };
        CHECK(count(" |") == 33);
        CHECK(count("| -431 ") == 1);                                // 31 frames back
        CHECK(count(" -83 0.0/15.1/15.1/13.5/1.5 |") == 1);          // the late one
        CHECK(count(" -69 0.0/0.1/0.1/13.5/1.5 d2.0 |") == 1);       // the skip after it
        CHECK(count(" d") == 1);
        CHECK(count(" 0 0.0/0.1/0.1/13.5/? |") == 1);                // not finished yet
    }

    // vr.side_events: every event arrives once and in order, an error ends it, and a slow answer does not hold the asker up
    {
        using Poll = lhobvr::SidePoll<int>;
        std::atomic<int> asked{0}, slow{0};
        Poll p;
        int e = 0;
        CHECK(!p.Next(e));
        p.Start(
            [&](int& out) {
                const int n = ++asked;
                if (n == 3) std::this_thread::sleep_for(std::chrono::milliseconds(60));  // SteamVR stuck for a while
                out = n;
                return n == 6 ? Poll::Answer::Stop : n == 2 ? Poll::Answer::Nothing : Poll::Answer::News;
            },
            [&](int64_t us) { if (us >= 50000) ++slow; }, 30000, std::chrono::milliseconds(1));
        CHECK(p.Running());
        std::vector<int> got;
        int64_t worstUs = 0;
        for (int i = 0; i < 400 && (got.empty() || got.back() != 6); ++i) {
            const auto from = std::chrono::steady_clock::now();
            while (p.Next(e)) got.push_back(e);
            worstUs = (std::max)(worstUs, static_cast<int64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - from).count()));
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK((got == std::vector<int>{1, 3, 4, 5, 6}));
        CHECK(slow == 1);
        CHECK(worstUs < 40000);  // never waited for the 60 ms answer
        p.Stop();
        CHECK(asked == 6);
        CHECK(!p.Next(e));
    }

    // vr.recover_reserve: a pretend SteamVR where a stop of `works` seconds or more refills the reserve
    {
        struct Run { int blinks = 0, wins = 0; double wonAt = -1, last = 0; };
        const auto play = [](double works, bool recover, bool everHeld, double loseEvery, double dashboardAt, double secs, bool blinkUnfocuses) {
            ReserveKeeper k;
            Run r;
            bool held = everHeld;
            const double dt = 1.0 / 72;
            double lose = loseEvery, unfocusedUntil = -1;
            for (double t = 0; t < secs; t += dt) {
                if (loseEvery > 0 && t >= lose) held = false, lose += loseEvery;
                const bool dash = dashboardAt > 0 && t >= dashboardAt && t < dashboardAt + 2;
                if (dash) held = true;
                ReservePause p{0, 0};
                std::string note;
                if (k.Frame(t, held, !dash && t >= unfocusedUntil, recover, false, p, note)) {
                    ++r.blinks, r.last = t;
                    t += p.seconds;
                    if (blinkUnfocuses) unfocusedUntil = t + 0.5;
                    if (works > 0 && p.seconds >= works) held = true;
                }
                if (note.rfind("won back", 0) == 0) ++r.wins, r.wonAt = t;
            }
            return r;
        };
        Run r = play(0.85, true, true, -1, -1, 600, false);
        CHECK(r.blinks == 0);  // smooth all along: never touches anything
        r = play(0.85, true, false, -1, -1, 600, false);
        CHECK(r.blinks == 0);  // never had a reserve: nothing to win back
        r = play(0.85, false, true, 100, -1, 190, false);
        CHECK(r.blinks == 0);  // switched off
        r = play(0.85, true, true, 100, -1, 190, false);
        CHECK(r.blinks == 1 && r.wins == 1 && r.wonAt < 103);  // as measured: one blink
        r = play(0.85, true, true, 100, -1, 190, true);
        CHECK(r.blinks == 1);  // SteamVR taking the focus during the blink is fine
        r = play(1.3, true, true, 100, -1, 190, false);
        CHECK(r.blinks == 2 && r.wins == 1);  // needs the longer one
        r = play(-1, true, true, 100, -1, 3000, false);
        CHECK(r.blinks == kBlinkCount);  // nothing works: gives up
        r = play(0.85, true, true, 5, -1, 600, false);
        CHECK(r.blinks <= 11);  // a bad link: at most one blink a minute
        r = play(0.85, true, true, 100, 100.5, 190, false);
        CHECK(r.blinks == 0);  // the dashboard refilled it first
    }

    // camera.settle_cameras_alone: Bilbo's hall, 28 cameras after loading's 17
    {
        Settle s;
        unsigned stable = 0;
        for (int i = 0; i < 100; ++i) if (s.Frame(17, 29)) stable = 17;
        CHECK(stable == 17);
        for (int i = 0; i < 29; ++i) CHECK(!s.Frame(28, 29));  // not before 30 frames
        CHECK(s.Frame(28, 29) && s.Frame(28, 29));
        CHECK(!s.Frame(10, 29));  // a short dip does not count
        CHECK(!s.Frame(28, 29));
    }

    {   // render.water_mirror_camera: what still water mirrors, drawn for an eye
        const float p = -0.11f, yaw = 0.6f, cp = std::cos(p), sp = std::sin(p), cy = std::cos(yaw), sy = std::sin(yaw);
        const float game[16] = {cy, 0, -sy, 0, -sy * sp, cp, -cy * sp, 0, sy * cp, sp, cy * cp, 0, 190, 18, 249, 1};
        const float eye[16] = {0.8f, 0, -0.6f, 0, 0, 1, 0, 0, 0.6f, 0, 0.8f, 0, 191, 19, 250, 1};
        for (const float side : {1.0f, -1.0f}) {  // up kept or turned over by the game
            float cam[16], out[16], level = 0;
            memcpy(cam, game, sizeof(cam));
            FlipHeight(cam, 13);
            for (int i = 4; i < 7; ++i) cam[i] *= side;
            CHECK(IsWaterMirror(cam, game, level) && std::fabs(level - 13) < 1e-3f);
            WaterMirrorOf(out, cam, game, eye, level);
            CHECK(std::fabs(out[12] - 191) < 1e-3f && std::fabs(out[13] - 7) < 1e-3f && std::fabs(out[14] - 250) < 1e-3f);
            CHECK(std::fabs(out[8] - 0.6f) < 1e-5f && std::fabs(out[9]) < 1e-5f && std::fabs(out[5] + side) < 1e-5f && std::fabs(out[0] - 0.8f) < 1e-5f);
        }
        float level = 0, other[16];
        CHECK(!IsWaterMirror(game, game, level));
        memcpy(other, game, sizeof(other));
        other[13] -= 3;  // only lower
        CHECK(!IsWaterMirror(other, game, level));
    }

    // play.ignore_camera_tilt: the player's camera, tilted (values from the game, 2026-12-22)
    {
        const float main[16] = {0.829f, 0, 0.559f, 0, -0.036f, 0.998f, 0.054f, 0, -0.558f, -0.065f, 0.827f, 0, 193.724f, 18.296f, 249.685f, 1};
        const float up[16] = {0.829f, 0, 0.559f, 0, 0.047f, 0.997f, -0.069f, 0, -0.557f, 0.083f, 0.826f, 0, 193.721f, 18.296f, 249.684f, 1};
        float a[16], b[16], inv[16], rel[16], other[16];
        CHECK(OnlyTilted(up, main, a, b));
        InvertRigid(inv, b), MatMul(rel, a, inv);
        for (int i = 0; i < 11; ++i) CHECK(std::fabs(rel[i] - (i % 5 == 0 ? 1.0f : 0.0f)) < 2e-3f);
        CHECK(std::fabs(a[8] + 0.559f) < 2e-3f && std::fabs(a[10] - 0.829f) < 2e-3f);
        memcpy(other, up, sizeof(other)), other[13] -= 2;  // somewhere else
        CHECK(!OnlyTilted(other, main, a, b));
        memcpy(other, up, sizeof(other)), FlipHeight(other, 18.296f);  // the water's
        CHECK(!OnlyTilted(other, main, a, b));
        const float cube[16] = {0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 193.724f, 18.296f, 249.685f, 1};  // a surround picture
        CHECK(!OnlyTilted(cube, main, a, b));
    }

    // camera.lens_table_reuse (BUG-036): areas bring new camera records for ever
    {
        static float recs[400][4];
        lens_table::Table keep, old;
        unsigned now = 1;
        bool allKept = true, allOld = true;
        for (int area = 0; area < 20; ++area)
            for (int picture = 0; picture < 5; ++picture, ++now)
                for (int k = 0; k < 20; ++k) {  // 20 records a picture, all new in each area
                    lens_table::Slot* s = keep.Find(recs[area * 20 + k], now, true);
                    allKept &= s && (picture == 0 ? s->gameFov == 0.0f : s->gameFov == 1.0f + k);
                    if (s) s->gameFov = 1.0f + k;
                    allOld &= old.Find(recs[area * 20 + k], now, false) != nullptr;
                }
        CHECK(allKept);
        CHECK(!allOld);  // the fault
        CHECK(keep.count == lens_table::Table::kSize);
        lens_table::Table busy;  // more records in one picture than places: none is taken from this picture
        for (int k = 0; k < 64; ++k) CHECK(busy.Find(recs[k], 7, true) != nullptr);
        CHECK(busy.Find(recs[70], 7, true) == nullptr && busy.Find(recs[70], 8, true) == nullptr);
        CHECK(busy.Find(recs[70], 9, true) != nullptr);
        CHECK(lens_table::GameValue(1.734f, 1.734f, 0.733f) == 0.733f && lens_table::GameValue(0.563f, 0.98f, 0.75f) == 0.563f);
        CHECK(lens_table::GameValue(1.734f, 1.734f, 0.0f) == 1.734f);  // the game's lens not known yet
    }

    // hud.world_icons_shape (BUG-037): the ring lands where and as big as outside VR
    {
        const float yaw = 0.7f, cam[16] = {std::cos(yaw), 0, -std::sin(yaw), 0, 0, 1, 0, 0, std::sin(yaw), 0, std::cos(yaw), 0, 194.1f, 18.2f, 248.9f, 1};
        const world_icons::Lens game{0.75f, 0.5625f}, used{1.734f, 0.98f};
        auto ring = [&](float dist, const world_icons::Lens& lens, float x, float y, float part, float (*p)[3]) {
            const float cx = x * dist * lens.TanX(), cy = y * dist * lens.TanY();
            for (int i = 0; i < 52; ++i) {
                const float a = part * 6.2831853f * (i / 2) / 25, r = i & 1 ? 0.022f : 0.0271f;
                const float v[3] = {cx + r * std::sin(a), cy + r * std::cos(a), dist};
                for (int k = 0; k < 3; ++k) p[i][k] = cam[12 + k] + v[0] * cam[k] + v[1] * cam[4 + k] + v[2] * cam[8 + k];
            }
        };
        float p[52][3], m[16];
        for (const auto& at : {std::pair<float, float>{0.0f, 0.0269f}, {0.4f, -0.3f}})
            for (float part : {1.0f, 0.4f}) {
                ring(0.75f / 1.734f, used, at.first, at.second, part, p);
                CHECK(world_icons::MeterMatrix(p, 52, cam, game, used, m));
                // its first corner is the top of the ring
                const float x = p[0][0] * m[0] + p[0][1] * m[4] + p[0][2] * m[8] + m[12], y = p[0][0] * m[1] + p[0][1] * m[5] + p[0][2] * m[9] + m[13];
                CHECK(std::fabs(x - at.first) < 0.003f && std::fabs(y - at.second - 0.0271f / game.TanY()) < 0.004f);
                CHECK(std::fabs(m[0] / std::cos(yaw) * game.TanX() - m[5] * game.TanY()) < 0.01f && m[15] == 1.0f);  // round on a 16:9 picture
            }
        ring(1.0f, game, 0, 0, 1, p);
        // the portrait: up, right and as big as outside VR
        float at[4], w[16] = {};
        for (int k = 0; k < 3; ++k) w[k] = 0.126f * cam[k], w[4 + k] = 0.126f * cam[4 + k], w[8 + k] = 0.126f * cam[8 + k], w[12 + k] = cam[12 + k] + 0.2f * cam[k] - 0.1f * cam[4 + k] + cam[8 + k];
        CHECK(world_icons::IsIcon(w, cam));
        world_icons::GameView(cam, game, m);
        for (int k = 0; k < 4; ++k) at[k] = w[12] * m[k] + w[13] * m[4 + k] + w[14] * m[8 + k] + m[12 + k];
        CHECK(std::fabs(at[0] / at[3] - 0.2f / game.TanX()) < 0.001f && std::fabs(at[1] / at[3] + 0.1f / game.TanY()) < 0.001f && std::fabs(at[2] / at[3] - 0.5f) < 0.001f);
        w[12] += 3;  // something in the scene
        CHECK(!world_icons::IsIcon(w, cam));
        p[20][1] += 0.01f;  // not a ring
        CHECK(!world_icons::MeterMatrix(p, 52, cam, game, used, m));
    }

    // render.chain_follows_eye: a point taken into an eye's view and back stays where it was
    // (values from the game with Dori on the chain, 2026-12-23)
    {
        const float game[16] = {1, 0, 0, 0, 0, 0.9954f, 0.0958f, 0, 0, -0.0958f, 0.9954f, 0, -8.932f, 10.069f, -0.266f, 1};
        const float eye[16] = {0.9397f, 0, -0.342f, 0, 0, 1, 0, 0, 0.342f, 0, 0.9397f, 0, -8.901f, 10.069f, -0.267f, 1};
        const float hand[3] = {-8.950f, 9.663f, 2.885f};
        float view[16], back[16], there[16], here[3], wrong[3];
        InvertRigid(view, eye), InvertRigid(back, view);
        for (int i = 0; i < 16; ++i) CHECK(std::fabs(back[i] - eye[i]) < 1e-3f);
        for (const float* way : {static_cast<const float*>(back), game}) {
            MatMul(there, view, way);
            for (int j = 0; j < 3; ++j) (way == back ? here : wrong)[j] = hand[0] * there[j] + hand[1] * there[4 + j] + hand[2] * there[8 + j] + there[12 + j];
        }
        for (int j = 0; j < 3; ++j) CHECK(std::fabs(here[j] - hand[j]) < 2e-3f);
        CHECK(std::fabs(wrong[0] - hand[0]) > 0.9f && std::fabs(wrong[1] - hand[1]) > 0.25f);  // the fault: a unit aside, 0.3 lower
    }

    // vr.second_eye: which sampler holds the game's depth picture, read from the shader's own table
    {
        std::vector<uint32_t> ps = {0xFFFF0300, 0, 0x42415443, 28, 0, 0xFFFF0300, 1, 28, 0, 0};  // head: 1 entry at byte 28
        const uint32_t entry[] = {48, 3 | 5u << 16, 1, 0, 0};                                    // name at 48, sampler, s5, 1 register
        ps.insert(ps.end(), entry, entry + 5);
        ps.resize(ps.size() + 5);
        std::memcpy(&ps[3 + 48 / 4], "g_SceneDepthTex", 16);
        ps[1] = 0x0000FFFE | static_cast<uint32_t>(ps.size() - 2) << 16;
        ps.push_back(0x0000FFFF);
        const auto names = shader_names::Read(ps.data());
        CHECK(names.size() == 1);
        CHECK(shader_names::SamplerOf(names, "g_SceneDepthTex") == 5);
        CHECK(shader_names::SamplerOf(names, "g_NormalsTex") == -1);
        const uint32_t none[] = {0xFFFF0300, 0x0000FFFF};
        CHECK(shader_names::Read(none).empty());
    }

    // render.steady_reflections: the change to a mirroring pixel shader
    {
        using namespace shader_scan;
        std::vector<uint32_t> ps = {0xFFFF0300, 0x0006FFFE}, out;
        ps.resize(8);
        std::memcpy(&ps[2], "sceneEnvmap_samplerCube", 24);
        const uint32_t dcl[] = {0x0200001F, 0x80000005, 0x90070003};             // dcl_texcoord v3.xyz
        const uint32_t nrm[] = {0x02000024, 0x80270001, 0x91E40003};             // nrm_pp r1.xyz, -v3
        const uint32_t normal[] = {0x02000024, 0x80270002, 0x90E40002};          // nrm_pp r2.xyz, v2 (left alone)
        const uint32_t mov[] = {0x02000001, 0x800F0800, 0x80E4001F};             // mov oC0, r31
        ps.insert(ps.end(), dcl, dcl + 3);
        ps.insert(ps.end(), normal, normal + 3);
        const size_t at = ps.size();
        ps.insert(ps.end(), nrm, nrm + 3);
        ps.insert(ps.end(), mov, mov + 3);
        ps.push_back(kEnd);
        CHECK(ShiftViewer(ps.data(), out) == Shift::Surface);
        CHECK(out.size() == ps.size() + 4 && Length(out.data()) == out.size());
        const uint32_t want[] = {0x03000002, 0x8007001E, 0x90E40003, 0xA0E400DF, 0x02000024, 0x80270001, 0x81E4001E};
        CHECK(std::memcmp(&out[at], want, sizeof(want)) == 0);  // r31 is taken, so r30
        CHECK(std::memcmp(out.data(), ps.data(), at * 4) == 0 && std::memcmp(&out[at + 7], &ps[at + 3], 16) == 0);
        auto twice = ps;  // not the known shape: leave alone
        twice.insert(twice.begin() + static_cast<long>(at), nrm, nrm + 3);
        CHECK(ShiftViewer(twice.data(), out) == Shift::None);
        // water you can see into: the look-through test keeps the eye's direction
        std::vector<uint32_t> w = {0xFFFF0300, 0x000CFFFE};
        w.resize(14);
        std::memcpy(&w[2], "sceneEnvmap_sampler2D depthBuffer_sampler", 42);
        const uint32_t body[] = {0x02000024, 0x80270003, 0x91E40003,              // nrm_pp r3.xyz, -v3
                                 0x02000024, 0x80070006, 0x80E40002,              // nrm r6.xyz, r2
                                 0x03000008, 0x80040000, 0x80E40006, 0x80E40003,  // dp3 r0.z, r6, r3 (look-through)
                                 0x03000008, 0x80080002, 0x80E40003, 0x80E40005,  // dp3 r2.w, r3, r5
                                 kEnd};
        w.insert(w.end(), body, body + 15);
        CHECK(ShiftViewer(w.data(), out) == Shift::Surface && out.size() == w.size() + 7);
        const uint32_t want2[] = {0x02000024, 0x8027001E, 0x91E40003, 0x03000002, 0x8007001F, 0x90E40003, 0xA0E400DF,
                                  0x02000024, 0x80270003, 0x81E4001F, 0x02000024, 0x80070006, 0x80E40002,
                                  0x03000008, 0x80040000, 0x80E40006, 0x80E4001E, 0x03000008, 0x80080002, 0x80E40003, 0x80E40005, kEnd};
        CHECK(std::memcmp(&out[14], want2, sizeof(want2)) == 0);
        w[w.size() - 11] = 0x80270006;  // no look-through test in the known shape
        CHECK(ShiftViewer(w.data(), out) == Shift::None);

        auto other = ps;  // no direction to the viewer at all
        other[at + 2] = 0x90E40003;
        CHECK(ShiftViewer(other.data(), out) == Shift::None);
        auto plain = ps;  // lamp glare: no surround picture, still shifted
        plain[2] ^= 0xFF, plain[4] ^= 0xFF;
        CHECK(ShiftViewer(plain.data(), out) == Shift::Surface);
    }

    // table.camp_screen: the time-of-day scene measured 2026-12-22
    {  // cutscene.bars_detect (BUG-033): corners measured in the opening cutscene
        using cinema_bars::IsBar;
        const float top[3][2] = {{-1.1f, 1.1f}, {1.1f, 1.1f}, {1.1f, 0.761f}}, low[3][2] = {{-1.1f, -0.755f}, {1.1f, -0.755f}, {1.1f, -1.1f}};
        CHECK(IsBar(top) && IsBar(low));
        const float fade[3][2] = {{-1.1f, 1.1f}, {1.1f, 1.1f}, {1.1f, -1.1f}};           // whole picture: a fade to black
        const float box[3][2] = {{0.553f, -0.425f}, {0.581f, -0.425f}, {0.581f, -0.515f}};  // a HUD icon
        const float half[3][2] = {{-1.1f, 1.1f}, {0.2f, 1.1f}, {0.2f, 0.761f}};          // not the whole width
        const float mid[3][2] = {{-1.1f, 0.2f}, {1.1f, 0.2f}, {1.1f, -0.2f}};            // a band across the middle
        const float px[3][2] = {{0.0f, 0.0f}, {1920.0f, 0.0f}, {1920.0f, 100.0f}};       // pixels, not screen space
        CHECK(!IsBar(fade) && !IsBar(box) && !IsBar(half) && !IsBar(mid) && !IsBar(px));
    }
    {
        camp_scene::State s;
        const float dt = 1.0f / 144;
        const float fire[3] = {-120.7f, 0.5f, 149.1f}, set[3] = {3.6f, -19.7f, -5.3f}, back[3] = {-120.4f, 0.6f, 149.3f};
        for (int i = 0; i < 500; ++i) CHECK(!camp_scene::Update(s, fire, dt));
        for (int i = 0; i < 26 * 144; ++i) CHECK(camp_scene::Update(s, set, dt));
        CHECK(!camp_scene::Update(s, back, dt));
        // walking over that spot, or starting there after loading, is normal play
        for (float x = 40; x > -40; x -= 0.05f) {
            const float p[3] = {x, -19.7f, -5.3f};
            CHECK(!camp_scene::Update(s, p, dt) || x > 39.9f);
        }
        camp_scene::Update(s, nullptr, dt);
        CHECK(!camp_scene::Update(s, set, dt));
    }

    // table.map_travel_screen: the journeys measured 2026-12-22
    {
        using namespace map_travel;
        struct Out { End end = End::None; float at = -1; };
        // cams/speed as functions of the time since the map closed
        const auto go = [](int playCams, auto camsAt, auto speedAt, auto holdsAt, bool jump) {
            State s;
            const float dt = 1.0f / 144;
            float pos[3] = {200, 15, 244};
            for (int i = 0; i < 200; ++i) Update(s, false, playCams, false, pos, dt);
            for (int i = 0; i < 400; ++i) Update(s, true, i < 30 ? playCams : 27, false, pos, dt);
            Out o;
            for (float t = 0; t < 200; t += dt) {
                if (jump && t > 0.02f && t < 0.02f + dt) pos[1] += 35;
                pos[0] += speedAt(t) * dt;
                const End e = Update(s, false, camsAt(t), holdsAt(t), pos, dt);
                if (e != End::None) { o.end = e; o.at = t; break; }
            }
            CHECK(!s.on);
            return o;
        };
        const auto never = [](float) { return false; };
        const auto flight = [](float t) { return t < 20.0f ? 12.0f : t < 20.5f ? 2.3f : t < 25.5f ? 20.0f : 0.5f; };
        Out o = go(35, [](float t) { return t < 25.6f ? 28 : 35; }, flight, never, true);
        CHECK(o.end == End::Arrived && o.at > 25.0f && o.at < 26.5f);  // the slow moment at 20 s does not end it
        o = go(28, [](float) { return 28; }, flight, never, true);
        CHECK(o.end == End::Arrived && o.at > 26.0f && o.at < 27.5f);  // an area where the cameras say nothing
        o = go(35, [](float t) { return t < 0.2f ? 27 : 35; }, [](float) { return 3.0f; }, never, false);
        CHECK(o.end == End::Closed && o.at < 0.3f);  // only closed: straight back to 3D
        o = go(28, [](float) { return 28; }, [](float) { return 3.0f; }, never, false);
        CHECK(o.end == End::Closed && o.at < 0.5f);
        o = go(35, [](float t) { return t < 3.7f ? 28 : 15; }, [](float) { return 0.0f; }, [](float t) { return t >= 3.7f; }, false);
        CHECK(o.end == End::Loading && o.at > 4.5f);  // 0.8 s after the event screen has taken over
        o = go(35, [](float) { return 28; }, [](float) { return 0.0f; }, never, false);
        CHECK(o.end == End::Timeout && o.at < 8.5f);  // never stuck on the flat screen
    }

    std::printf("unit_tests: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
