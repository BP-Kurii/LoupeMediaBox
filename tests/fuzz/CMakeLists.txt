if(WIN32) # (setenv; the decoders are the same everywhere, the Linux builds cover them)
    return()
endif()

add_library(lmb_fuzz_targets STATIC fuzz_targets.cpp)
target_link_libraries(lmb_fuzz_targets PUBLIC lmb_core_internal)
lmb_set_warnings(lmb_fuzz_targets)

add_executable(lmb_fuzz_replay replay_main.cpp)
target_link_libraries(lmb_fuzz_replay PRIVATE lmb_fuzz_targets)
lmb_set_warnings(lmb_fuzz_replay)
add_test(NAME lmb_fuzz_replay
         COMMAND lmb_fuzz_replay "${PROJECT_SOURCE_DIR}/tests/data" "${CMAKE_CURRENT_SOURCE_DIR}/findings")
set_tests_properties(lmb_fuzz_replay PROPERTIES TIMEOUT 900)

if(LMB_BUILD_FUZZERS)
    add_executable(lmb_fuzz fuzz_main.cpp)
    target_link_libraries(lmb_fuzz PRIVATE lmb_fuzz_targets)
    target_link_options(lmb_fuzz PRIVATE -fsanitize=fuzzer)
endif()
