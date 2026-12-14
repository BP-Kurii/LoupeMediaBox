add_executable(lmb_render main.cpp)
target_link_libraries(lmb_render PRIVATE lmb_core)
lmb_set_warnings(lmb_render)
