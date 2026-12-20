# Windows-only parts: the APO DLL (loaded by audiodg.exe) and aeq.exe.

# --- APO
add_library(AudioEQApo SHARED
  apo/aeq_apo.cpp
  apo/dllmain.cpp
  apo/AudioEQApo.def)
target_include_directories(AudioEQApo PRIVATE common apo)
target_link_libraries(AudioEQApo PRIVATE aeq_core ole32 oleaut32 advapi32)
target_compile_definitions(AudioEQApo PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000)
target_compile_options(AudioEQApo PRIVATE /W4 /permissive-)

# --- aeq.exe (CLI + service)
add_executable(aeq
  tool/aeq.cpp
  tool/endpoints.cpp)
target_include_directories(aeq PRIVATE common)
target_link_libraries(aeq PRIVATE aeq_core ole32 advapi32)
target_compile_definitions(aeq PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000)
target_compile_options(aeq PRIVATE /W4 /permissive-)

# --- functional APO test (plays the audio engine's role)
add_executable(apo_test tests/apo_test.cpp)
target_include_directories(apo_test PRIVATE common)
target_link_libraries(apo_test PRIVATE ole32 advapi32)
target_compile_definitions(apo_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000)
add_dependencies(apo_test AudioEQApo)
add_test(NAME apo COMMAND apo_test $<TARGET_FILE:AudioEQApo>)
