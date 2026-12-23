# Test program without the game (BUG-015): cmake -S tools/reserve_test -B <build folder> -A x64
# reserve_test.exe <seconds> <only this way back, -1 all> <first way back>
cmake_minimum_required(VERSION 3.20)
project(reserve_test CXX)
set(CMAKE_CXX_STANDARD 20)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/openxr-sdk" xr EXCLUDE_FROM_ALL)
add_executable(reserve_test reserve_test.cpp)
target_link_libraries(reserve_test openxr_loader d3d11 dxgi winmm)
