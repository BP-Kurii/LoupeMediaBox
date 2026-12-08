add_executable(lmb_win32_demo WIN32 main.cpp)
target_link_libraries(lmb_win32_demo PRIVATE lmb_win32 comdlg32 shell32)
lmb_set_warnings(lmb_win32_demo)
