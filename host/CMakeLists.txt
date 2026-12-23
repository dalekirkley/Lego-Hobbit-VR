# LEGO Hobbit VR - 64-bit OpenXR host (lhobvr-host.exe).
#
# Builds fear-vr's x64 OpenXR host (MIT, third_party/fear-vr @ 85b3af1, see
# THIRD_PARTY_NOTICES.md) from the pinned checkout, plus our patches in
# host/patches (Steam Frame controller profile, D-014). The 32-bit mod
# (d3d9.dll) talks to it over fear-vr's shared-memory protocol v6
# (src/common/protocol.h): the host publishes per-eye head poses, the mod
# renders each eye and hands the images back. Separate build directory, x64:
#
#   cmake -S host -B build-host -A x64
#   cmake --build build-host --config Release
cmake_minimum_required(VERSION 3.24)
project(LegoHPVRHost VERSION 0.0.1 LANGUAGES C CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Configure the host with -A x64.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Dynamic C runtime: the OpenXR SDK's static loader is built /MD.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

set(FEARVR_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/fear-vr)
include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/fearvr_patches.cmake)
set(FEARVR_VERSION_LABEL "lhobvr")
# fear-vr's helpers use CMAKE_CURRENT_SOURCE_DIR for the template and git hash.
set(_saved_src ${CMAKE_CURRENT_SOURCE_DIR})
set(CMAKE_CURRENT_SOURCE_DIR ${FEARVR_ROOT})
include(${FEARVR_ROOT}/cmake/fearvr-warnings.cmake)
include(${FEARVR_ROOT}/cmake/fearvr-version.cmake)
set(CMAKE_CURRENT_SOURCE_DIR ${_saved_src})

add_library(fearvr-common INTERFACE)
target_include_directories(fearvr-common INTERFACE ${FEARVR_ROOT}/src/common)

# fear-vr's host CMake looks for the SDK here; point it at our pinned 1.1.65.
set(FEARVR_OPENXR_SDK_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/openxr-sdk CACHE PATH "" FORCE)
add_subdirectory(${FEARVR_ROOT}/src/host64 ${CMAKE_BINARY_DIR}/host64)
target_include_directories(fearvr-host PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})  # reserve_keeper.h (patch 0019)
set_target_properties(fearvr-host PROPERTIES OUTPUT_NAME "lhobvr-host")
