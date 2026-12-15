# Cross-compile toolchain for ARM64 handhelds (e.g. R36H, RK3566).
#
# Usage (with an aarch64 sysroot that has SDL2 + GLES headers/libs):
#   cmake -S . -B build-arm64 \
#       -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-aarch64-linux-gnu.cmake \
#       -DCARN_SYSROOT=/path/to/sysroot
#   PKG_CONFIG_LIBDIR=$CARN_SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig \
#   PKG_CONFIG_SYSROOT_DIR=$CARN_SYSROOT \
#       cmake --build build-arm64 -j
#
# Native builds on the device itself need no toolchain file.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
# Needed so find_library searches <sysroot>/usr/lib/aarch64-linux-gnu
# (without it, multiarch library dirs are not searched at all).
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu)

if(CARN_SYSROOT)
    list(APPEND CMAKE_FIND_ROOT_PATH ${CARN_SYSROOT})
endif()

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
