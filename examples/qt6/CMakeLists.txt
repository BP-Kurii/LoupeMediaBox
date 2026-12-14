add_executable(lmb_qt_example main.cpp)
target_link_libraries(lmb_qt_example PRIVATE lmb_qt6)
lmb_set_warnings(lmb_qt_example)
if(NOT MSVC)
    # Qt's int-based APIs (sizes, indexes) make -Wsign-conversion noisy in UI code.
    target_compile_options(lmb_qt_example PRIVATE -Wno-sign-conversion)
endif()
