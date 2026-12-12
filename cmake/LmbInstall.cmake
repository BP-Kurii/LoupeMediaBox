# Install rules: the libraries, their headers, the CMake package (find_package(LoupeMediaBox)),
# pkg-config files and the Qt Designer plugin. Components for packages (e.g. Debian's split):
#   Runtime        liblmb_core.so.<soversion>         Development   headers, .so link, CMake, pkg-config
#   Qt6            liblmb_qt6.so.<soversion>          Designer      the Qt Designer plugin
#   Win32          lmb_win32.dll
# Not installed: tests, demos, tools, lmb_core_internal.

include(CMakePackageConfigHelpers)

set(LMB_CMAKE_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/LoupeMediaBox")
set(LMB_PKGCONFIG_DIR "${CMAKE_INSTALL_LIBDIR}/pkgconfig")

function(lmb_install_library target export component)
    install(TARGETS ${target} EXPORT ${export}
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT ${component}
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT ${component} NAMELINK_COMPONENT Development
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Development)
    install(EXPORT ${export} NAMESPACE LoupeMediaBox:: DESTINATION "${LMB_CMAKE_DIR}" COMPONENT Development)
    if(LMB_INSTALL_RPATH) # (plus the folders of libraries outside the system's, e.g. Qt's)
        set_target_properties(${target} PROPERTIES INSTALL_RPATH "$ORIGIN" INSTALL_RPATH_USE_LINK_PATH TRUE)
    endif()
endfunction()

# --- the core
lmb_install_library(lmb_core LoupeMediaBoxTargets Runtime)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/core/include/lmb" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}" COMPONENT Development
        FILES_MATCHING PATTERN "*.h")
install(FILES "${PROJECT_BINARY_DIR}/core/generated/lmb/version.h" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/lmb" COMPONENT Development)

# --- the Qt 6 widget and its Designer plugin
if(TARGET lmb_qt6)
    lmb_install_library(lmb_qt6 LoupeMediaBox_qt6Targets Qt6)
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/adapters/qt6/include/lmb/qt" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/lmb"
            COMPONENT Development FILES_MATCHING PATTERN "*.h")
    if(TARGET lmb_qt6_designer)
        set(LMB_DESIGNER_PLUGIN_DIR "${LMB_QT6_INSTALL_PLUGINS}/designer" CACHE STRING
            "Where `cmake --install` puts the Qt Designer plugin (relative to the prefix, or absolute)")
        install(TARGETS lmb_qt6_designer LIBRARY DESTINATION "${LMB_DESIGNER_PLUGIN_DIR}" COMPONENT Designer
                                         RUNTIME DESTINATION "${LMB_DESIGNER_PLUGIN_DIR}" COMPONENT Designer)
        if(LMB_INSTALL_RPATH)
            if(IS_ABSOLUTE "${LMB_DESIGNER_PLUGIN_DIR}")
                set(_lmb_plugin_dir "${LMB_DESIGNER_PLUGIN_DIR}")
            else()
                set(_lmb_plugin_dir "${CMAKE_INSTALL_PREFIX}/${LMB_DESIGNER_PLUGIN_DIR}")
            endif()
            file(RELATIVE_PATH _lmb_to_libdir "${_lmb_plugin_dir}" "${CMAKE_INSTALL_FULL_LIBDIR}")
            set_target_properties(lmb_qt6_designer PROPERTIES INSTALL_RPATH "$ORIGIN/${_lmb_to_libdir}" INSTALL_RPATH_USE_LINK_PATH TRUE)
        endif()
    endif()
endif()

# --- the Win32 control
if(TARGET lmb_win32)
    lmb_install_library(lmb_win32 LoupeMediaBox_win32Targets Win32)
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/adapters/win32/include/lmb/win32" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/lmb"
            COMPONENT Development FILES_MATCHING PATTERN "*.h")
endif()

# --- the CMake package
configure_package_config_file("${PROJECT_SOURCE_DIR}/cmake/LoupeMediaBoxConfig.cmake.in"
    "${PROJECT_BINARY_DIR}/cmake/LoupeMediaBoxConfig.cmake" INSTALL_DESTINATION "${LMB_CMAKE_DIR}")
# 0.x: only the same minor version is compatible (like the SONAME); from 1.0 the same major
if(PROJECT_VERSION_MAJOR EQUAL 0)
    set(_lmb_compat SameMinorVersion)
else()
    set(_lmb_compat SameMajorVersion)
endif()
write_basic_package_version_file("${PROJECT_BINARY_DIR}/cmake/LoupeMediaBoxConfigVersion.cmake"
    VERSION ${PROJECT_VERSION} COMPATIBILITY ${_lmb_compat})
install(FILES "${PROJECT_BINARY_DIR}/cmake/LoupeMediaBoxConfig.cmake" "${PROJECT_BINARY_DIR}/cmake/LoupeMediaBoxConfigVersion.cmake"
        DESTINATION "${LMB_CMAKE_DIR}" COMPONENT Development)

# --- pkg-config (relocatable: the prefix is found from the .pc file's folder)
if(NOT WIN32)
    file(RELATIVE_PATH LMB_PC_TO_PREFIX "/prefix/${LMB_PKGCONFIG_DIR}" "/prefix")
    if(BUILD_SHARED_LIBS)
        set(LMB_PC_CORE_DEFINES "-DLMB_SHARED")
        set(LMB_PC_QT_DEFINES "-DLMB_SHARED -DLMB_QT_SHARED")
    endif()
    set(LMB_PC_DL "${CMAKE_DL_LIBS}")
    if(LMB_PC_DL)
        set(LMB_PC_DL "-l${LMB_PC_DL}")
    endif()
    configure_file("${PROJECT_SOURCE_DIR}/cmake/loupemediabox.pc.in" "${PROJECT_BINARY_DIR}/cmake/loupemediabox.pc" @ONLY)
    install(FILES "${PROJECT_BINARY_DIR}/cmake/loupemediabox.pc" DESTINATION "${LMB_PKGCONFIG_DIR}" COMPONENT Development)
    if(TARGET lmb_qt6)
        configure_file("${PROJECT_SOURCE_DIR}/cmake/loupemediabox-qt6.pc.in" "${PROJECT_BINARY_DIR}/cmake/loupemediabox-qt6.pc" @ONLY)
        install(FILES "${PROJECT_BINARY_DIR}/cmake/loupemediabox-qt6.pc" DESTINATION "${LMB_PKGCONFIG_DIR}" COMPONENT Development)
    endif()
endif()
