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
#include "core/project.h"
#include "render/camera_hook.h"
#include "schema_gen.h"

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
        CHECK(c.All().count("hud.panel") == 0);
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
    // SHA-256 known-answer test ("abc")
    CHECK(Sha256Bytes("abc", 3) == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
    // Known build table
    CHECK(FindKnownBuild("072E25E2C0BE8619D92ACD4AE14319164D2EE1CDB1425A295EC2E0F6E2F5C998") != nullptr);
    CHECK(FindKnownBuild("00") == nullptr);

    std::printf("unit_tests: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
