# Cross-compile for 64-bit ARM Linux (Raspberry Pi OS 64-bit, ARM servers) from x86-64 Linux
# with the GNU cross compiler (Debian/Ubuntu: g++-aarch64-linux-gnu). CTest runs the test
# programs through qemu's user-mode emulation (Debian/Ubuntu: qemu-user).

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(LMB_AARCH64_PREFIX aarch64-linux-gnu)
set(CMAKE_C_COMPILER   ${LMB_AARCH64_PREFIX}-gcc)
set(CMAKE_CXX_COMPILER ${LMB_AARCH64_PREFIX}-g++)

# only the target's libraries and headers (the host's Qt, FFmpeg etc. are x86-64)
set(CMAKE_FIND_ROOT_PATH /usr/${LMB_AARCH64_PREFIX})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

find_program(LMB_QEMU_AARCH64 qemu-aarch64)
if(LMB_QEMU_AARCH64)
    # -L: the target's dynamic loader and libraries (libstdc++, libc) for the emulated programs
    set(CMAKE_CROSSCOMPILING_EMULATOR ${LMB_QEMU_AARCH64} -L /usr/${LMB_AARCH64_PREFIX})
endif()
