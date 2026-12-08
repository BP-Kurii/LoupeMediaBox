find_package(Qt6 6.2 QUIET COMPONENTS Widgets)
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
target_include_directories(lmb_qt6 PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(lmb_qt6 PUBLIC lmb_core Qt6::Widgets)
target_compile_definitions(lmb_qt6 PRIVATE LMB_QT_BUILDING)
if(BUILD_SHARED_LIBS)
    target_compile_definitions(lmb_qt6 PUBLIC LMB_QT_SHARED)
endif()
lmb_set_warnings(lmb_qt6)

# Qt Designer plugin (optional: needs Qt's Designer development files). Install it by copying
# the library into <Qt plugins>/designer, or point QT_PLUGIN_PATH at its parent directory.
find_package(Qt6 6.2 QUIET COMPONENTS UiPlugin)
if(Qt6UiPlugin_FOUND)
    set_target_properties(lmb_qt6 PROPERTIES POSITION_INDEPENDENT_CODE ON) # (linked into the plugin module)
    add_library(lmb_qt6_designer MODULE designer/loupe_media_box_plugin.h designer/loupe_media_box_plugin.cpp)
    target_link_libraries(lmb_qt6_designer PRIVATE lmb_qt6 Qt6::UiPlugin)
    set_target_properties(lmb_qt6_designer PROPERTIES LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/designer
                                                      RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/designer)
    lmb_set_warnings(lmb_qt6_designer)
else()
    message(STATUS "LoupeMediaBox: Qt6 UiPlugin not found, the Qt Designer plugin is skipped")
endif()
