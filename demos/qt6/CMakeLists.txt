add_executable(lmb_qt_demo main.cpp)
target_link_libraries(lmb_qt_demo PRIVATE lmb_qt6)
lmb_set_warnings(lmb_qt_demo)
if(NOT MSVC)
    # Qt's int-based APIs (sizes, indexes) make -Wsign-conversion noisy in UI code.
    target_compile_options(lmb_qt_demo PRIVATE -Wno-sign-conversion)
endif()
