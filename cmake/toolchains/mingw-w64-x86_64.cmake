# Cross-compile for 64-bit Windows from Linux with MinGW-w64.
# CTest runs the resulting .exe files through Wine (CMAKE_CROSSCOMPILING_EMULATOR).

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(LMB_MINGW_PREFIX x86_64-w64-mingw32)
set(CMAKE_C_COMPILER   ${LMB_MINGW_PREFIX}-gcc)
set(CMAKE_CXX_COMPILER ${LMB_MINGW_PREFIX}-g++)
set(CMAKE_RC_COMPILER  ${LMB_MINGW_PREFIX}-windres)

set(CMAKE_FIND_ROOT_PATH /usr/${LMB_MINGW_PREFIX})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Link the GCC runtime statically, so the executables run under Wine (and on
# Windows) without shipping libgcc/libstdc++ DLLs.
set(CMAKE_EXE_LINKER_FLAGS_INIT    "-static-libgcc -static-libstdc++")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-static-libgcc -static-libstdc++")

find_program(LMB_WINE wine)
if(LMB_WINE)
    set(CMAKE_CROSSCOMPILING_EMULATOR ${LMB_WINE})
endif()
