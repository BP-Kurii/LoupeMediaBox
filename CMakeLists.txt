cmake_minimum_required(VERSION 3.21)

project(LoupeMediaBox
    VERSION 1.0.0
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
option(LMB_HARDENING            "Hardening: fortified libc calls, stack protector, full RELRO, PIE; MSVC CFG/CET" ON)
option(LMB_STATIC_CXX_RUNTIME   "Link libstdc++/libgcc into lmb_core (GCC/Clang on Linux; for the Python wheel)" OFF)
option(LMB_BUILD_FUZZERS        "Build the libFuzzer targets (clang; preset linux-fuzz)" OFF)
option(LMB_INSTALL              "Install rules (libraries, headers, CMake package, pkg-config, Designer plugin)" ${PROJECT_IS_TOP_LEVEL})

include(GNUInstallDirs)

# The ABI version in the libraries' names (SONAME). While the version starts with 0 any minor
# version may change the ABI, so it is MAJOR.MINOR then (liblmb_core.so.0.1), later MAJOR.
if(PROJECT_VERSION_MAJOR EQUAL 0)
    set(LMB_SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR})
else()
    set(LMB_SOVERSION ${PROJECT_VERSION_MAJOR})
endif()
set(LMB_QT_MIN_VERSION 6.2)

# Installed libraries find each other (and the Designer plugin finds lmb_qt6) without
# LD_LIBRARY_PATH when the prefix is not a system one; system prefixes get no RUNPATH.
if(NOT "${CMAKE_INSTALL_FULL_LIBDIR}" IN_LIST CMAKE_C_IMPLICIT_LINK_DIRECTORIES AND NOT APPLE AND NOT WIN32)
    set(LMB_INSTALL_RPATH TRUE)
endif()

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

# Hardening (the decoders read files from anywhere): it turns some memory errors that slipped
# through into a clean abort and makes the rest harder to exploit. Distribution builds set
# most of this anyway; this gives every build the same.
if(LMB_HARDENING)
    if(MSVC)
        add_compile_options(/guard:cf)
        add_link_options(/guard:cf /DYNAMICBASE /NXCOMPAT $<$<EQUAL:${CMAKE_SIZEOF_VOID_P},8>:/CETCOMPAT>)
    elseif(MINGW)
        add_link_options(-Wl,--dynamicbase -Wl,--nxcompat $<$<EQUAL:${CMAKE_SIZEOF_VOID_P},8>:-Wl,--high-entropy-va>)
    elseif(UNIX AND NOT APPLE)
        # fortify needs optimization (not Debug) and conflicts with the sanitizers' own checks
        if(NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize")
            set(_lmb_fortify 3)
            if((CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 12)
               OR (CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 16))
                set(_lmb_fortify 2)
            endif()
            add_compile_options("$<$<NOT:$<CONFIG:Debug>>:-U_FORTIFY_SOURCE;-D_FORTIFY_SOURCE=${_lmb_fortify}>")
        endif()
        add_compile_options(-fstack-protector-strong)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
            add_compile_options(-fcf-protection=full)
        endif()
        add_link_options(-Wl,-z,relro -Wl,-z,now -Wl,-z,noexecstack)
        include(CheckPIESupported)
        check_pie_supported(LANGUAGES C CXX)
        set(CMAKE_POSITION_INDEPENDENT_CODE ON) # (with check_pie_supported: executables are PIE)
    endif()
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

if(LMB_INSTALL)
    include(cmake/LmbInstall.cmake)
endif()

if(LMB_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
if(LMB_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)
    add_subdirectory(tools/bench) # (uses lmb_core_internal from tests)
endif()

if(LMB_BUILD_DEMOS)
    add_subdirectory(examples)
    add_subdirectory(demo)
    if(TARGET lmb_qt6)
        add_subdirectory(apps/viewer)
    endif()
endif()
