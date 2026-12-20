cmake_minimum_required(VERSION 3.16)
project(AudioEQ VERSION 0.1.0 LANGUAGES CXX)

# Static CRT on Windows: the APO runs inside audiodg.exe and must not depend
# on a VC++ redistributable being installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ---- Portable DSP core (used by the Windows APO, the CLI and the tests)
add_library(aeq_core STATIC
  core/src/biquad.cpp
  core/src/effects.cpp
  core/src/processor.cpp
  core/src/profile.cpp)
target_include_directories(aeq_core PUBLIC core/include)
if(MSVC)
  target_compile_options(aeq_core PRIVATE /W4)
else()
  target_compile_options(aeq_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# ---- Offline tool: run a WAV file through a profile
add_executable(aeq_cli tools/aeq_cli.cpp tools/wav.cpp)
target_link_libraries(aeq_cli PRIVATE aeq_core)

enable_testing()

if(WIN32)
  add_subdirectory(windows)
endif()

# ---- Tests
add_executable(aeq_tests tests/test_core.cpp)
target_link_libraries(aeq_tests PRIVATE aeq_core)
add_test(NAME core COMMAND aeq_tests)
