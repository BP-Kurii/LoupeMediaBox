# Measuring tools (not run by CTest: timings need a quiet machine)
add_executable(lmb_bench_adjustments bench_adjustments.cpp)
target_link_libraries(lmb_bench_adjustments PRIVATE lmb_core_internal)
lmb_set_warnings(lmb_bench_adjustments)

# The public API through the shared library, as a host sees it
add_executable(lmb_bench_api bench_api.cpp)
target_link_libraries(lmb_bench_api PRIVATE lmb_core)
lmb_set_warnings(lmb_bench_api)
