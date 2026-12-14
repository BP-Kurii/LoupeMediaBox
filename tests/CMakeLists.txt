# Two virtual monitors for the Qt tests (QT_QPA_PLATFORM=offscreen:configfile=...). Relative to
# the tests' working directory: Qt splits the platform arguments at ':', so a Windows drive
# letter would cut the path.
file(RELATIVE_PATH LMB_TWO_SCREENS "${CMAKE_CURRENT_BINARY_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/qt/two_screens.json")

add_executable(lmb_tests
    test_main.cpp
    test_signal.cpp
    test_property.cpp
    test_zoom.cpp
    test_layers.cpp
    test_render.cpp
    test_codecs.cpp
    test_before_events.cpp
    test_encoders.cpp
    test_blend.cpp
    test_groups.cpp
    test_masks.cpp
    test_svg.cpp
    test_playback.cpp
    test_panel.cpp
    test_layer_cache.cpp
    test_video.cpp
    test_hwdec.cpp
    test_vfr.cpp
    test_zip.cpp
    test_json.cpp
    test_image_loader.cpp
    test_color.cpp
    test_downscale.cpp
    test_compose_rows.cpp
    test_partial_render.cpp
    test_psd_layers.cpp
    test_heif.cpp
    test_lmb.cpp
    test_transform.cpp
    test_custom_panel.cpp
    test_editing.cpp
    test_text.cpp
    test_layer_style.cpp
    test_markers.cpp
    test_sync.cpp
    test_minimap.cpp
    test_hotkeys.cpp
    test_still_enhance.cpp
    test_still_frame.cpp
    test_docks.cpp
    test_adjustments.cpp
    test_audio.cpp
    test_security.cpp
)
target_link_libraries(lmb_tests PRIVATE lmb_core_internal)
target_compile_definitions(lmb_tests PRIVATE LMB_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
lmb_set_warnings(lmb_tests)
if(NOT MSVC)
    target_compile_options(lmb_tests PRIVATE -Wno-conversion -Wno-sign-conversion)
endif()

add_test(NAME lmb_tests COMMAND lmb_tests)

# The C API, used from plain C against the shared library.
add_executable(lmb_c_api_tests c_api/test_c_api.c)
target_link_libraries(lmb_c_api_tests PRIVATE lmb_core)
set_target_properties(lmb_c_api_tests PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
if(NOT MSVC)
    target_compile_options(lmb_c_api_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    find_library(LMB_LIBM m)
    if(LMB_LIBM)
        target_link_libraries(lmb_c_api_tests PRIVATE ${LMB_LIBM})
    endif()
endif()
target_compile_definitions(lmb_c_api_tests PRIVATE LMB_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
add_test(NAME lmb_c_api_tests COMMAND lmb_c_api_tests)

if(TARGET lmb_qt6)
    add_executable(lmb_qt_tests qt/test_qt_adapter.cpp)
    target_include_directories(lmb_qt_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(lmb_qt_tests PRIVATE lmb_qt6)
    find_package(Qt6 QUIET COMPONENTS Test) # QTest::keyClick goes through the shortcut map like real keys
    if(TARGET Qt6::Test)
        target_link_libraries(lmb_qt_tests PRIVATE Qt6::Test)
        target_compile_definitions(lmb_qt_tests PRIVATE LMB_HAVE_QTEST=1)
    endif()
    target_compile_definitions(lmb_qt_tests PRIVATE LMB_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    lmb_set_warnings(lmb_qt_tests)
    if(NOT MSVC)
        target_compile_options(lmb_qt_tests PRIVATE -Wno-conversion -Wno-sign-conversion)
    endif()
    add_test(NAME lmb_qt_tests COMMAND lmb_qt_tests)
        # two virtual monitors (fullscreen monitor choice)
    set_tests_properties(lmb_qt_tests PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen:configfile=${LMB_TWO_SCREENS};LMB_HWDEC=off")
    # the Qt Designer plugin, loaded like Designer and QUiLoader load it
    find_package(Qt6 QUIET COMPONENTS UiTools)
    if(TARGET lmb_qt6_designer AND TARGET Qt6::UiTools)
        add_executable(lmb_qt_designer_tests qt/test_designer_plugin.cpp)
        target_link_libraries(lmb_qt_designer_tests PRIVATE lmb_qt6 Qt6::UiTools Qt6::UiPlugin Qt6::Widgets)
        target_compile_definitions(lmb_qt_designer_tests PRIVATE LMB_DESIGNER_PLUGIN="$<TARGET_FILE:lmb_qt6_designer>"
                                                                  LMB_DESIGNER_DIR="$<TARGET_FILE_DIR:lmb_qt6_designer>"
                                                                  LMB_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
        add_dependencies(lmb_qt_designer_tests lmb_qt6_designer)
        add_test(NAME lmb_qt_designer_tests COMMAND lmb_qt_designer_tests)
        set_tests_properties(lmb_qt_designer_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;LMB_HWDEC=off;LMB_AUDIO=none")
    endif()
endif()

# Python binding (ctypes over the C API). Uses the project venv if present
# (it has PySide6 for the widget tests), otherwise the system Python; the
# PySide6 tests are skipped when PySide6 is missing.
# Not in sanitizer builds: an ASan-instrumented library can't be loaded into a
# normal Python process (the ASan runtime would have to come first).
if(BUILD_SHARED_LIBS AND NOT CMAKE_CROSSCOMPILING AND NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize")
    if(WIN32 AND EXISTS "${PROJECT_SOURCE_DIR}/.venv/Scripts/python.exe")
        set(LMB_PYTHON_DEFAULT "${PROJECT_SOURCE_DIR}/.venv/Scripts/python.exe")
    elseif(NOT WIN32 AND EXISTS "${PROJECT_SOURCE_DIR}/.venv/bin/python")
        set(LMB_PYTHON_DEFAULT "${PROJECT_SOURCE_DIR}/.venv/bin/python")
    else()
        find_package(Python3 COMPONENTS Interpreter QUIET)
        set(LMB_PYTHON_DEFAULT "${Python3_EXECUTABLE}")
    endif()
    set(LMB_PYTHON "${LMB_PYTHON_DEFAULT}" CACHE FILEPATH "Python interpreter for the Python adapter tests")
    if(LMB_PYTHON)
        add_test(NAME lmb_python_tests
                 COMMAND ${LMB_PYTHON} -m unittest discover -s ${CMAKE_CURRENT_SOURCE_DIR}/python -v)
        set_tests_properties(lmb_python_tests PROPERTIES ENVIRONMENT
            "LMB_CORE_LIBRARY=$<TARGET_FILE:lmb_core>;PYTHONPATH=${PROJECT_SOURCE_DIR}/adapters/python;QT_QPA_PLATFORM=offscreen:configfile=${LMB_TWO_SCREENS};LMB_HWDEC=off")
        # the Python demo applications (demo/python/<app>/<toolkit>): their headless self tests
        # (the media players play a video; the editors write into a folder)
        set(demo_arg_mediaplayer ${CMAKE_CURRENT_SOURCE_DIR}/data/video/av_h264_aac.mp4)
        set(demo_arg_imageeditor ${CMAKE_CURRENT_BINARY_DIR}/demo_selftest)
        set(demo_arg_mask_paint ${CMAKE_CURRENT_BINARY_DIR}/demo_selftest_mask)
        foreach(demo mediaplayer/qt/mediaplayer_qt.py mediaplayer/tk/mediaplayer_tk.py
                     imageeditor/qt/imageeditor_qt.py imageeditor/tk/imageeditor_tk.py
                     mask_paint/qt/maskpaint_qt.py mask_paint/tk/maskpaint_tk.py)
            string(REPLACE "/" "_" demo_name "${demo}")
            string(REPLACE ".py" "" demo_name "${demo_name}")
            string(REGEX REPLACE "/.*" "" demo_app "${demo}")
            add_test(NAME lmb_demo_python_${demo_name}_selftest
                     COMMAND ${LMB_PYTHON} ${PROJECT_SOURCE_DIR}/demo/python/${demo} --selftest ${demo_arg_${demo_app}})
            set_tests_properties(lmb_demo_python_${demo_name}_selftest PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77 ENVIRONMENT
                "LMB_CORE_LIBRARY=$<TARGET_FILE:lmb_core>;QT_QPA_PLATFORM=offscreen;LMB_AUDIO=none;LMB_HWDEC=off")
        endforeach()
        # the generated P/Invoke layer of the .NET binding matches c_api.h
        add_test(NAME lmb_dotnet_native_current
                 COMMAND ${LMB_PYTHON} ${PROJECT_SOURCE_DIR}/tools/dotnet/generate_native.py --check)
        # the designer properties of every adapter (WinForms, WPF, Avalonia, Qt, PySide) match their table
        add_test(NAME lmb_designer_properties_current
                 COMMAND ${LMB_PYTHON} ${PROJECT_SOURCE_DIR}/tools/designer/generate_designer_properties.py --check)
        # the .NET layer style definitions match the core's style schema (read through the Python binding)
        add_test(NAME lmb_style_definitions_current
                 COMMAND ${LMB_PYTHON} ${PROJECT_SOURCE_DIR}/tools/designer/generate_style_definitions.py --check)
        set_tests_properties(lmb_style_definitions_current PROPERTIES ENVIRONMENT "LMB_CORE_LIBRARY=$<TARGET_FILE:lmb_core>")
        # the Python package: type stubs current, and the wheel installs and works (tools/python, adapters/python/lmb_build)
        add_test(NAME lmb_python_stubs_current
                 COMMAND ${LMB_PYTHON} ${PROJECT_SOURCE_DIR}/tools/python/generate_stubs.py --check)
        # mypy (dev only, in the project venv): the package with its stubs, a typical use, and
        # stubtest (the stubs against the imported package)
        execute_process(COMMAND ${LMB_PYTHON} -c "import mypy" RESULT_VARIABLE LMB_NO_MYPY OUTPUT_QUIET ERROR_QUIET)
        if(LMB_NO_MYPY EQUAL 0)
            add_test(NAME lmb_python_mypy
                     COMMAND ${LMB_PYTHON} -m mypy loupemediabox ${CMAKE_CURRENT_SOURCE_DIR}/python/typecheck_sample.py
                     WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/adapters/python)
            add_test(NAME lmb_python_stubtest
                     COMMAND ${LMB_PYTHON} -m mypy.stubtest loupemediabox.core loupemediabox.tk loupemediabox.qt
                             --allowlist stubtest_allowlist.txt
                     WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/adapters/python)
            set_tests_properties(lmb_python_stubtest PROPERTIES ENVIRONMENT
                "LMB_CORE_LIBRARY=$<TARGET_FILE:lmb_core>;QT_QPA_PLATFORM=offscreen;LMB_HWDEC=off;LMB_AUDIO=none")
        endif()
        add_test(NAME lmb_python_wheel
                 COMMAND ${LMB_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/python/check_wheel.py $<TARGET_FILE:lmb_core>)
        set_tests_properties(lmb_python_wheel PROPERTIES ENVIRONMENT "LMB_HWDEC=off;LMB_AUDIO=none")
        # docs/events.md lists every core event and every binding mirrors it
        add_test(NAME lmb_events_list_current
                 COMMAND ${LMB_PYTHON} ${PROJECT_SOURCE_DIR}/tools/events/generate_events.py --check)
        # binary compatibility within the major version: layouts, virtual tables and exported
        # symbols against abi/<platform>/ (skips itself without clang)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_test(NAME lmb_abi_check
                     COMMAND ${LMB_PYTHON} ${PROJECT_SOURCE_DIR}/tools/abi/abi_check.py --lib $<TARGET_FILE:lmb_core>
                             --generated ${PROJECT_BINARY_DIR}/core/generated)
        endif()
    endif()
    # .NET binding: its own console test runner, when the SDK is there
    find_program(LMB_DOTNET dotnet)
    if(LMB_DOTNET)
        add_test(NAME lmb_dotnet_tests
                 COMMAND ${LMB_DOTNET} run --project ${CMAKE_CURRENT_SOURCE_DIR}/dotnet/LoupeMediaBox.Core.Tests -c Release)
        set_tests_properties(lmb_dotnet_tests PROPERTIES RUN_SERIAL TRUE ENVIRONMENT
            "LMB_CORE_LIBRARY=$<TARGET_FILE:lmb_core>;LMB_HWDEC=off;LMB_AUDIO=none;DOTNET_CLI_TELEMETRY_OPTOUT=1;DOTNET_NOLOGO=1")
        # the Avalonia control in a headless Avalonia session (the package comes from NuGet)
        add_test(NAME lmb_dotnet_avalonia_tests
                 COMMAND ${LMB_DOTNET} run --project ${CMAKE_CURRENT_SOURCE_DIR}/dotnet/LoupeMediaBox.Avalonia.Tests -c Release)
        set_tests_properties(lmb_dotnet_avalonia_tests PROPERTIES RUN_SERIAL TRUE ENVIRONMENT
            "LMB_CORE_LIBRARY=$<TARGET_FILE:lmb_core>;LMB_HWDEC=off;LMB_AUDIO=none;DOTNET_CLI_TELEMETRY_OPTOUT=1;DOTNET_NOLOGO=1")
        # the WPF and WinForms controls (Windows): two-way data binding
        if(WIN32)
            add_test(NAME lmb_dotnet_windows_tests
                     COMMAND ${LMB_DOTNET} run --project ${CMAKE_CURRENT_SOURCE_DIR}/dotnet/LoupeMediaBox.Windows.Tests -c Release)
            set_tests_properties(lmb_dotnet_windows_tests PROPERTIES RUN_SERIAL TRUE ENVIRONMENT
                "LMB_CORE_LIBRARY=$<TARGET_FILE:lmb_core>;LMB_HWDEC=off;LMB_AUDIO=none;DOTNET_CLI_TELEMETRY_OPTOUT=1;DOTNET_NOLOGO=1")
        endif()
        # the Avalonia demo applications (demo/dotnet/<app>/avalonia): their headless self tests
        set(dotnet_arg_mediaplayer ${CMAKE_CURRENT_SOURCE_DIR}/data/video/av_h264_aac.mp4)
        set(dotnet_arg_imageeditor ${CMAKE_CURRENT_BINARY_DIR}/demo_selftest_dotnet)
        set(dotnet_arg_mask_paint ${CMAKE_CURRENT_BINARY_DIR}/demo_selftest_dotnet_mask)
        foreach(app mediaplayer imageeditor mask_paint)
            add_test(NAME lmb_demo_dotnet_${app}_avalonia_selftest
                     COMMAND ${LMB_DOTNET} run --project ${PROJECT_SOURCE_DIR}/demo/dotnet/${app}/avalonia -c Release --
                             --selftest ${dotnet_arg_${app}})
            set_tests_properties(lmb_demo_dotnet_${app}_avalonia_selftest PROPERTIES RUN_SERIAL TRUE TIMEOUT 600 SKIP_RETURN_CODE 77 ENVIRONMENT
                "LMB_CORE_LIBRARY=$<TARGET_FILE:lmb_core>;LMB_HWDEC=off;LMB_AUDIO=none;DOTNET_CLI_TELEMETRY_OPTOUT=1;DOTNET_NOLOGO=1")
        endforeach()
    endif()
    # WPF / WinForms adapters: built only (they run on Windows). Needs an SDK with the
    # Windows Desktop SDK (Microsoft's, e.g. in ~/.dotnet; distribution builds lack it).
    find_program(LMB_DOTNET_DESKTOP dotnet PATHS "$ENV{HOME}/.dotnet" NO_DEFAULT_PATH)
    if(LMB_DOTNET_DESKTOP)
        foreach(adapter Wpf WinForms)
            add_test(NAME lmb_dotnet_${adapter}_build
                     COMMAND ${LMB_DOTNET_DESKTOP} build ${PROJECT_SOURCE_DIR}/adapters/dotnet/LoupeMediaBox.${adapter} -c Release)
            set_tests_properties(lmb_dotnet_${adapter}_build PROPERTIES RUN_SERIAL TRUE ENVIRONMENT
                "DOTNET_CLI_TELEMETRY_OPTOUT=1;DOTNET_NOLOGO=1")
        endforeach()
        add_test(NAME lmb_dotnet_windows_tests_build
                 COMMAND ${LMB_DOTNET_DESKTOP} build ${CMAKE_CURRENT_SOURCE_DIR}/dotnet/LoupeMediaBox.Windows.Tests -c Release)
        set_tests_properties(lmb_dotnet_windows_tests_build PROPERTIES RUN_SERIAL TRUE ENVIRONMENT
            "DOTNET_CLI_TELEMETRY_OPTOUT=1;DOTNET_NOLOGO=1")
        # the WPF / WinForms demo applications: built only (they run on Windows, with --selftest there)
        foreach(app mediaplayer imageeditor mask_paint)
            foreach(toolkit wpf winforms)
                add_test(NAME lmb_demo_dotnet_${app}_${toolkit}_build
                         COMMAND ${LMB_DOTNET_DESKTOP} build ${PROJECT_SOURCE_DIR}/demo/dotnet/${app}/${toolkit} -c Release)
                set_tests_properties(lmb_demo_dotnet_${app}_${toolkit}_build PROPERTIES RUN_SERIAL TRUE ENVIRONMENT
                    "DOTNET_CLI_TELEMETRY_OPTOUT=1;DOTNET_NOLOGO=1")
            endforeach()
        endforeach()
    endif()
endif()

# Win32 adapter (Windows, or under Wine via the windows-cross preset)
if(TARGET lmb_win32)
    add_executable(lmb_win32_tests win32/test_win32_adapter.cpp)
    target_include_directories(lmb_win32_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(lmb_win32_tests PRIVATE lmb_win32)
    target_compile_definitions(lmb_win32_tests PRIVATE LMB_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    lmb_set_warnings(lmb_win32_tests)
    if(NOT MSVC)
        target_compile_options(lmb_win32_tests PRIVATE -Wno-conversion -Wno-sign-conversion)
    endif()
    add_test(NAME lmb_win32_tests COMMAND lmb_win32_tests)
endif()

# The tests that only use the public API, built again against the shared
# library: a symbol that is missing LMB_API then fails to link here.
add_executable(lmb_public_api_tests
    test_main.cpp
    test_signal.cpp
    test_property.cpp
    test_zoom.cpp
    test_layers.cpp
    test_render.cpp
    test_before_events.cpp
    test_blend.cpp
    test_groups.cpp
)
target_link_libraries(lmb_public_api_tests PRIVATE lmb_core)
lmb_set_warnings(lmb_public_api_tests)
if(NOT MSVC)
    target_compile_options(lmb_public_api_tests PRIVATE -Wno-conversion -Wno-sign-conversion)
endif()
add_test(NAME lmb_public_api_tests COMMAND lmb_public_api_tests)
# Tests never use the GPU (it may be busy with other work, e.g. ML training):
# LMB_HWDEC=off for the adapter tests; lmb_tests clears LMB_HWDEC itself
# (test_main.cpp) and runs its GPU test only with LMB_TEST_HWDEC=1.
set_tests_properties(lmb_c_api_tests lmb_public_api_tests PROPERTIES ENVIRONMENT "LMB_HWDEC=off")

# Installing into an empty prefix and building programs against it (find_package, pkg-config),
# like a distribution package or a project using the installed library would.
if(LMB_INSTALL AND UNIX AND NOT APPLE AND NOT CMAKE_CROSSCOMPILING AND BUILD_SHARED_LIBS AND NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize")
    set(_lmb_install_qt OFF)
    if(TARGET lmb_qt6)
        set(_lmb_install_qt ON)
    endif()
    set(_lmb_designer_dir "")
    if(TARGET lmb_qt6_designer)
        set(_lmb_designer_dir "${LMB_DESIGNER_PLUGIN_DIR}")
    endif()
    add_test(NAME lmb_install
             COMMAND ${CMAKE_COMMAND} "-DBUILD_DIR=${PROJECT_BINARY_DIR}" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/install_test"
                     "-DVERSION=${PROJECT_VERSION}" "-DSOVERSION=${LMB_SOVERSION}" "-DLIBDIR=${CMAKE_INSTALL_LIBDIR}"
                     "-DINCLUDEDIR=${CMAKE_INSTALL_INCLUDEDIR}" "-DGENERATOR=${CMAKE_GENERATOR}" "-DC_COMPILER=${CMAKE_C_COMPILER}"
                     "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}" "-DWITH_QT6=${_lmb_install_qt}" "-DQT6_DIR=${Qt6_DIR}"
                     "-DDESIGNER_DIR=${_lmb_designer_dir}" -P "${CMAKE_CURRENT_SOURCE_DIR}/install/run_install_test.cmake")
    set_tests_properties(lmb_install PROPERTIES TIMEOUT 600)
endif()

# Fuzz targets: replayed over the test data and the saved findings in every build; with
# LMB_BUILD_FUZZERS also as a libFuzzer program (tests/fuzz)
add_subdirectory(fuzz)
