cmake_minimum_required(VERSION 3.21)

project(LoupeMediaBox
    VERSION 0.1.0
    DESCRIPTION "Cross-platform media widget library (core + host adapters)"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_SHARED_LIBS        "Build lmb_core as a shared library" ON)
option(LMB_BUILD_TESTS          "Build the unit tests"               ON)
option(LMB_BUILD_DEMOS          "Build the demo programs"            ON)
option(LMB_WARNINGS_AS_ERRORS   "Treat compiler warnings as errors"  ON)
option(LMB_BUILD_QT6_ADAPTER    "Build the Qt6 adapter (skipped if Qt6 is missing)" ON)
option(LMB_BUILD_WIN32_ADAPTER  "Build the Win32 adapter (Windows only)" ON)

# Everything that runs (executables + DLLs) lands in one folder, so Windows
# (and Wine) find lmb_core.dll next to the test and demo executables.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

if(MSVC)
    # /bigobj: test files with many lambdas exceed the default section limit; /MP: compile in parallel
    add_compile_options(/bigobj /MP)
    # getenv/sscanf are used portably on purpose; MSVC's "_s" replacements don't exist elsewhere.
    # NOMINMAX: <windows.h> must not turn std::min/std::max into macros.
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

function(lmb_set_warnings target)
    if(MSVC)
        # C4251: std members in exported classes. Harmless as long as host and
        # library use the same compiler; the C API will be the stable ABI.
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /wd4251)
        if(LMB_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion)
        if(LMB_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

add_subdirectory(core)

if(LMB_BUILD_QT6_ADAPTER)
    add_subdirectory(adapters/qt6)
endif()

if(WIN32 AND LMB_BUILD_WIN32_ADAPTER)
    add_subdirectory(adapters/win32)
endif()

if(LMB_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
if(LMB_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)
    add_subdirectory(tools/bench) # (uses lmb_core_internal from tests)
endif()

if(LMB_BUILD_DEMOS)
    add_subdirectory(demos)
    add_subdirectory(demo)
    if(TARGET lmb_qt6)
        add_subdirectory(apps/viewer)
    endif()
endif()
