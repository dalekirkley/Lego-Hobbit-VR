cmake_minimum_required(VERSION 3.24)
project(LegoHobbitVR VERSION 0.9.1 LANGUAGES C CXX)

# The game is 32-bit: the proxy must be built for Win32 (x86).
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "Configure with -A Win32 (the game is 32-bit).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static C runtime: nothing extra for the user to install in the game folder.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE
                        LHOBVR_VERSION="${PROJECT_VERSION}")
add_compile_options(/W4 /utf-8 /permissive-)

# --- settings table generated from config/schema.json ---
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# fear-vr (MIT, pinned): our patches go on before anything uses its headers
include(${CMAKE_SOURCE_DIR}/cmake/fearvr_patches.cmake)
set(SCHEMA_JSON ${CMAKE_SOURCE_DIR}/config/schema.json)
set(SCHEMA_GEN ${CMAKE_BINARY_DIR}/gen/schema_gen.h)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/gen)
add_custom_command(
  OUTPUT ${SCHEMA_GEN}
  COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/gen_schema.py ${SCHEMA_JSON} ${SCHEMA_GEN}
  DEPENDS ${SCHEMA_JSON} ${CMAKE_SOURCE_DIR}/tools/gen_schema.py
  COMMENT "Generating settings table from schema.json")
add_custom_target(schema_gen DEPENDS ${SCHEMA_GEN})

# --- MinHook (BSD-2-Clause), compiled from the pinned checkout ---
set(MINHOOK_DIR ${CMAKE_SOURCE_DIR}/third_party/minhook)
if(NOT EXISTS ${MINHOOK_DIR}/src/hook.c)
  message(FATAL_ERROR "MinHook missing: git clone --branch v1.3.4 https://github.com/TsudaKageyu/minhook third_party/minhook")
endif()
add_library(minhook STATIC
  ${MINHOOK_DIR}/src/buffer.c ${MINHOOK_DIR}/src/hook.c ${MINHOOK_DIR}/src/trampoline.c
  ${MINHOOK_DIR}/src/hde/hde32.c ${MINHOOK_DIR}/src/hde/hde64.c)
target_include_directories(minhook PUBLIC ${MINHOOK_DIR}/include)
target_compile_options(minhook PRIVATE /W0)

# --- pure logic shared by the mod and the unit tests ---
add_library(lhobvr_core STATIC
  src/core/config.cpp
  src/core/fake_cloud.cpp
  src/core/pcconfig.cpp
  src/core/version_check.cpp
  src/input/press_script.cpp)
add_dependencies(lhobvr_core schema_gen)
target_include_directories(lhobvr_core PUBLIC src ${CMAKE_BINARY_DIR}/gen)
target_link_libraries(lhobvr_core PUBLIC bcrypt)

# --- the mod: d3d9.dll proxy ---
add_library(lhobvr_d3d9 SHARED
  src/core/dllmain.cpp
  src/core/entry.cpp
  src/core/exports.cpp
  src/core/system_d3d9.cpp
  src/core/config_live.cpp
  src/core/test_profile.cpp
  src/core/game_settings.cpp
  src/core/time_scale.cpp
  src/core/d3d9.def
  src/diagnostics/log.cpp
  src/diagnostics/gpu_time.cpp
  src/audio/audio_clock.cpp
  src/diagnostics/crash_log.cpp
  src/diagnostics/watch.cpp
  src/diagnostics/frame_grab.cpp
  src/diagnostics/frame_stats.cpp
  src/diagnostics/mem_scan.cpp
  src/diagnostics/sleep_watch.cpp
  src/diagnostics/slow_frame.cpp
  src/core/load_cap.cpp
  src/diagnostics/hitch_probe.cpp
  src/input/xinput_hook.cpp
  src/render/d3d9_hooks.cpp
  src/render/camera_hook.cpp
  src/render/ex_pools.cpp
  src/render/tabletop.cpp src/input/cutscene_ff.cpp src/render/hud_panel.cpp src/render/reflections.cpp src/render/player_marker.cpp src/render/ribbons.cpp src/render/target_ring.cpp
  src/render/second_eye.cpp src/render/vignette.cpp
    src/render/motion_bars.cpp src/render/osd.cpp src/ui/vr_options.cpp
  src/vr/xr_bridge.cpp)
# fear-vr's shared IPC contract (MIT, pinned checkout) - the 64-bit host is
# built from the same headers (host/CMakeLists.txt).
target_include_directories(lhobvr_d3d9 PRIVATE ${CMAKE_SOURCE_DIR}/third_party/fear-vr/src/common)
target_link_libraries(lhobvr_d3d9 PRIVATE lhobvr_core minhook)
set_target_properties(lhobvr_d3d9 PROPERTIES OUTPUT_NAME d3d9 PREFIX "")
# Safe exception handlers are incompatible with naked asm stubs only if they
# use SEH; ours don't, but keep the linker from complaining about MinHook.
target_link_options(lhobvr_d3d9 PRIVATE /SAFESEH:NO)

# --- tests (no headset needed) ---
add_executable(unit_tests tests/unit_tests.cpp)
target_link_libraries(unit_tests PRIVATE lhobvr_core)
target_include_directories(unit_tests PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/host ${CMAKE_SOURCE_DIR}/third_party/fear-vr/src/common)

# Stand-in "game": links d3d9.lib, so Windows loads d3d9.dll from bin/ = ours.
add_executable(d3d9_harness WIN32 tests/d3d9_harness.cpp)
target_include_directories(d3d9_harness PRIVATE src)
target_link_libraries(d3d9_harness PRIVATE d3d9 shell32)
target_link_options(d3d9_harness PRIVATE /SUBSYSTEM:CONSOLE /ENTRY:wmainCRTStartup)
add_dependencies(d3d9_harness lhobvr_d3d9)
