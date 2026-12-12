add_library(lmb_win32
    include/lmb/win32/loupe_media_box_control.h
    src/loupe_media_box_control.cpp
)
add_library(LoupeMediaBox::win32 ALIAS lmb_win32)
target_include_directories(lmb_win32 PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                                            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
set_target_properties(lmb_win32 PROPERTIES EXPORT_NAME win32 VERSION ${PROJECT_VERSION} SOVERSION ${LMB_SOVERSION})
target_link_libraries(lmb_win32 PUBLIC lmb_core user32 gdi32 imm32)
target_compile_definitions(lmb_win32 PRIVATE LMB_WIN32_BUILDING PUBLIC UNICODE _UNICODE)
if(BUILD_SHARED_LIBS)
    target_compile_definitions(lmb_win32 PUBLIC LMB_WIN32_SHARED)
endif()
lmb_set_warnings(lmb_win32)
