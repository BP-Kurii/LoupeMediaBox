add_subdirectory(cli)

if(TARGET lmb_qt6)
    add_subdirectory(qt6)
endif()

if(TARGET lmb_win32)
    add_subdirectory(win32)
endif()
