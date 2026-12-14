find_package(Qt6 ${LMB_QT_MIN_VERSION} QUIET COMPONENTS Widgets)
if(NOT Qt6_FOUND)
    message(STATUS "LoupeMediaBox: Qt6 not found, Qt6 adapter and demo are skipped")
    return()
endif()

set(CMAKE_AUTOMOC ON)

add_library(lmb_qt6
    include/lmb/qt/export.h
    include/lmb/qt/loupe_media_box_widget.h
    src/loupe_media_box_widget.cpp
)
add_library(LoupeMediaBox::qt6 ALIAS lmb_qt6)
target_include_directories(lmb_qt6 PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                                          $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
set_target_properties(lmb_qt6 PROPERTIES EXPORT_NAME qt6 VERSION ${PROJECT_VERSION} SOVERSION ${LMB_SOVERSION})
target_link_libraries(lmb_qt6 PUBLIC lmb_core Qt6::Widgets)
target_compile_definitions(lmb_qt6 PRIVATE LMB_QT_BUILDING)
if(BUILD_SHARED_LIBS)
    target_compile_definitions(lmb_qt6 PUBLIC LMB_QT_SHARED)
endif()
lmb_set_warnings(lmb_qt6)

# Qt Designer plugin (optional: needs Qt's Designer development files). `cmake --install` puts
# it into <prefix>/<Qt's plugin folder>/designer (with the prefix /usr: the system Qt's Designer);
# LMB_DESIGNER_PLUGIN_DIR overrides that. Or point QT_PLUGIN_PATH at the parent of its folder.
find_package(Qt6 ${LMB_QT_MIN_VERSION} QUIET COMPONENTS UiPlugin)
if(Qt6UiPlugin_FOUND)
    set(LMB_QT6_INSTALL_PLUGINS "${QT6_INSTALL_PLUGINS}" CACHE INTERNAL "Qt's plugin folder, relative to its prefix")
    set_target_properties(lmb_qt6 PROPERTIES POSITION_INDEPENDENT_CODE ON) # (linked into the plugin module)
    find_package(Qt6 ${LMB_QT_MIN_VERSION} QUIET COMPONENTS Designer)
    add_library(lmb_qt6_designer MODULE designer/loupe_media_box_plugin.h designer/loupe_media_box_plugin.cpp designer/designer.qrc)
    target_link_libraries(lmb_qt6_designer PRIVATE lmb_qt6 Qt6::UiPlugin)
    set_target_properties(lmb_qt6_designer PROPERTIES AUTORCC ON)
    if(Qt6Designer_FOUND) # the "Edit Layers..." dialog needs Designer's extension interfaces
        target_sources(lmb_qt6_designer PRIVATE designer/content_dialog.h designer/content_dialog.cpp)
        target_link_libraries(lmb_qt6_designer PRIVATE Qt6::Designer)
        target_compile_definitions(lmb_qt6_designer PRIVATE LMB_DESIGNER_TASK_MENU)
    endif()
    set_target_properties(lmb_qt6_designer PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/designer
                                                      RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/designer)
    lmb_set_warnings(lmb_qt6_designer)
else()
    message(STATUS "LoupeMediaBox: Qt6 UiPlugin not found, the Qt Designer plugin is skipped")
endif()
