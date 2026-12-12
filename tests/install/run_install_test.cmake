# Installs the build into an empty prefix and builds programs against it, the way a package
# (or a project using the installed library) would: through find_package and through
# pkg-config. Run by CTest (lmb_install):
#   cmake -DBUILD_DIR=... -DWORK_DIR=... -DVERSION=... -DSOVERSION=... -DLIBDIR=... -DINCLUDEDIR=...
#         -DGENERATOR=... -DC_COMPILER=... -DCXX_COMPILER=... -DWITH_QT6=ON|OFF -DQT6_DIR=...
#         -DDESIGNER_DIR=... -P run_install_test.cmake

cmake_minimum_required(VERSION 3.21) # (policies: IN_LIST)

function(run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "failed (${result}): ${ARGN}\n${out}\n${err}")
    endif()
    set(run_output "${out}" PARENT_SCOPE)
endfunction()

function(expect_output program text)
    run(${CMAKE_COMMAND} -E env "LD_LIBRARY_PATH=${PREFIX}/${LIBDIR}" ${program})
    if(NOT run_output MATCHES "${text}")
        message(FATAL_ERROR "${program}: expected '${text}', got: ${run_output}")
    endif()
endfunction()

set(PREFIX "${WORK_DIR}/prefix")
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

run(${CMAKE_COMMAND} --install "${BUILD_DIR}" --prefix "${PREFIX}")

# --- what is installed: exactly the library, its headers and the package files
set(expected
    "${LIBDIR}/liblmb_core.so.${VERSION}"
    "${LIBDIR}/liblmb_core.so.${SOVERSION}"
    "${LIBDIR}/liblmb_core.so"
    "${INCLUDEDIR}/lmb/lmb.h"
    "${INCLUDEDIR}/lmb/c_api.h"
    "${INCLUDEDIR}/lmb/version.h"
    "${LIBDIR}/cmake/LoupeMediaBox/LoupeMediaBoxConfig.cmake"
    "${LIBDIR}/cmake/LoupeMediaBox/LoupeMediaBoxConfigVersion.cmake"
    "${LIBDIR}/cmake/LoupeMediaBox/LoupeMediaBoxTargets.cmake"
    "${LIBDIR}/pkgconfig/loupemediabox.pc")
if(WITH_QT6)
    list(APPEND expected
        "${LIBDIR}/liblmb_qt6.so.${VERSION}"
        "${LIBDIR}/liblmb_qt6.so.${SOVERSION}"
        "${LIBDIR}/liblmb_qt6.so"
        "${INCLUDEDIR}/lmb/qt/loupe_media_box_widget.h"
        "${LIBDIR}/cmake/LoupeMediaBox/LoupeMediaBox_qt6Targets.cmake"
        "${LIBDIR}/pkgconfig/loupemediabox-qt6.pc")
    if(DESIGNER_DIR)
        list(APPEND expected "${DESIGNER_DIR}/liblmb_qt6_designer.so")
    endif()
endif()
foreach(f IN LISTS expected)
    if(NOT EXISTS "${PREFIX}/${f}")
        message(FATAL_ERROR "not installed: ${f}")
    endif()
endforeach()
file(GLOB_RECURSE installed RELATIVE "${PREFIX}" "${PREFIX}/*")
foreach(f IN LISTS installed)
    # nothing else: no executables, no internal headers or test libraries
    if(f MATCHES "^bin/|internal|/src/|test|demo" OR (NOT f MATCHES "^${INCLUDEDIR}/lmb/" AND NOT f IN_LIST expected
                                                        AND NOT f MATCHES "/cmake/LoupeMediaBox/LoupeMediaBox.*Targets-.*\\.cmake$"))
        message(FATAL_ERROR "installed but not expected: ${f}")
    endif()
endforeach()

# --- a project using find_package
set(cmake_args -S "${CMAKE_CURRENT_LIST_DIR}/consumer" -B "${WORK_DIR}/consumer" -G "${GENERATOR}"
    "-DCMAKE_C_COMPILER=${C_COMPILER}" "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}" "-DCMAKE_PREFIX_PATH=${PREFIX}" "-DQt6_DIR=${QT6_DIR}"
    "-DEXPECTED_VERSION=${VERSION}" "-DWITH_QT6=${WITH_QT6}" -DCMAKE_BUILD_TYPE=Release)
run(${CMAKE_COMMAND} ${cmake_args})
run(${CMAKE_COMMAND} --build "${WORK_DIR}/consumer")
expect_output("${WORK_DIR}/consumer/core_consumer" "core ok")
expect_output("${WORK_DIR}/consumer/c_consumer" "c ok \\(${VERSION}")
if(WITH_QT6)
    expect_output("${WORK_DIR}/consumer/qt_consumer" "qt ok")
endif()

# --- pkg-config
find_program(PKG_CONFIG pkg-config)
if(NOT PKG_CONFIG)
    message(STATUS "pkg-config not found: that part is skipped")
    return()
endif()
set(pc_env "PKG_CONFIG_PATH=${PREFIX}/${LIBDIR}/pkgconfig")
run(${CMAKE_COMMAND} -E env ${pc_env} ${PKG_CONFIG} --modversion loupemediabox)
string(STRIP "${run_output}" pc_version)
if(NOT pc_version STREQUAL VERSION)
    message(FATAL_ERROR "pkg-config version ${pc_version}, expected ${VERSION}")
endif()
run(${CMAKE_COMMAND} -E env ${pc_env} ${PKG_CONFIG} --cflags --libs loupemediabox)
separate_arguments(flags UNIX_COMMAND "${run_output}")
run(${C_COMPILER} "${CMAKE_CURRENT_LIST_DIR}/consumer/c_main.c" ${flags} -o "${WORK_DIR}/c_pkgconfig")
expect_output("${WORK_DIR}/c_pkgconfig" "c ok")
if(WITH_QT6)
    run(${CMAKE_COMMAND} -E env ${pc_env} ${PKG_CONFIG} --cflags --libs loupemediabox-qt6)
    separate_arguments(flags UNIX_COMMAND "${run_output}")
    run(${CXX_COMPILER} -std=c++20 -fPIC "${CMAKE_CURRENT_LIST_DIR}/consumer/qt_main.cpp" ${flags} -o "${WORK_DIR}/qt_pkgconfig")
    expect_output("${WORK_DIR}/qt_pkgconfig" "qt ok")
endif()
file(REMOVE_RECURSE "${WORK_DIR}")
