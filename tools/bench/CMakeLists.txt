# Measuring tools (not run by CTest: timings need a quiet machine)
add_executable(lmb_bench_adjustments bench_adjustments.cpp)
target_link_libraries(lmb_bench_adjustments PRIVATE lmb_core_internal)
lmb_set_warnings(lmb_bench_adjustments)
