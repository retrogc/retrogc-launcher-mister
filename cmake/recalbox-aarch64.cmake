# Cross-compiles the Recalbox launcher for 64-bit Raspberry Pi (4, 5...):
#   cmake -B build-recalbox-aarch64 -DRETROGC_PLATFORM=recalbox \
#         -DCMAKE_TOOLCHAIN_FILE=cmake/recalbox-aarch64.cmake
# Needs Debian / Ubuntu's g++-aarch64-linux-gnu. The binary is static: no Recalbox sysroot needed.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(TRIPLE aarch64-linux-gnu)
set(CMAKE_C_COMPILER ${TRIPLE}-gcc)
set(CMAKE_CXX_COMPILER ${TRIPLE}-g++)
set(CMAKE_STRIP ${TRIPLE}-strip)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
