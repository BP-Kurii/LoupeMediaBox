add_executable(lmb_demo_mediaplayer_qt6 main.cpp)
target_link_libraries(lmb_demo_mediaplayer_qt6 PRIVATE lmb_qt6)
lmb_set_warnings(lmb_demo_mediaplayer_qt6)
# bin/ is self-contained: the libraries next to the executable
set_target_properties(lmb_demo_mediaplayer_qt6 PROPERTIES BUILD_RPATH "\$ORIGIN" INSTALL_RPATH "\$ORIGIN")
if(NOT MSVC)
    target_compile_options(lmb_demo_mediaplayer_qt6 PRIVATE -Wno-sign-conversion -Wno-conversion)
endif()
if(LMB_BUILD_TESTS)
    add_test(NAME lmb_demo_mediaplayer_qt6_selftest
             COMMAND lmb_demo_mediaplayer_qt6 --selftest ${PROJECT_SOURCE_DIR}/tests/data/video/av_h264_aac.mp4)
    set_tests_properties(lmb_demo_mediaplayer_qt6_selftest PROPERTIES
                         ENVIRONMENT "QT_QPA_PLATFORM=offscreen;LMB_AUDIO=none;LMB_HWDEC=off" TIMEOUT 120)
endif()
