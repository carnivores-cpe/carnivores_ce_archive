# Carnivores CE - Linux (64-bit) build using the OpenGL renderer.
#
#   cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-linux -j
#
# The game executable expects the original HUNTDAT data next to it
# (it chdirs to the executable directory at startup). Audio uses
# OpenAL Soft loaded at runtime (libopenal.so.1); without it the
# backend degrades to silence.
cmake_minimum_required(VERSION 3.16)
project(CarnivoresCE CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# OpenGL ES 3.0 renderer path (ARM handhelds without X11/Wayland,
# e.g. R36H via SDL KMSDRM). Auto-enabled for aarch64 targets; can
# also be forced on desktop Mesa for testing (-DCARN_GLES=ON).
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(CARN_GLES_DEFAULT ON)
else()
    set(CARN_GLES_DEFAULT OFF)
endif()
option(CARN_GLES "OpenGL ES 3.0 renderer" ${CARN_GLES_DEFAULT})
if(CARN_GLES)
    add_compile_definitions(CARN_GLES)
    find_library(CARN_GL_LIB NAMES GLESv3 GLESv2)
    if(NOT CARN_GL_LIB AND DEFINED CARN_SYSROOT)
        find_library(CARN_GL_LIB NAMES GLESv3 GLESv2
            PATHS ${CARN_SYSROOT}/usr/lib/aarch64-linux-gnu NO_DEFAULT_PATH)
    endif()
    if(NOT CARN_GL_LIB)
        message(FATAL_ERROR
            "libGLESv2 not found. For cross builds, download the ARM64 "
            "dev packages into a sysroot (see README-R36H.md / build-r36.sh) "
            "and pass -DCARN_SYSROOT=<sysroot>.")
    endif()
else()
    set(CARN_GL_LIB GL)
endif()
message(STATUS "CARN_GLES=${CARN_GLES} (GL lib: ${CARN_GL_LIB})")

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)

set(ENGINE_SOURCES
    engine/CE_AI.cpp
    engine/CE_Characters.cpp
    engine/CE_EnhancedSound.cpp
    engine/CE_Game.cpp
    engine/CE_Hunt.cpp
    engine/CE_Interface.cpp
    engine/CE_messageconsole.cpp
    engine/CE_Network_Singleplayer.cpp
    engine/CE_RenderGL.cpp
    engine/CE_Resources.cpp
    engine/CE_vehicle.cpp
    engine/mathematics.cpp
    engine/xmlParser.cpp
    engine/IrrXML1.2/irrXML.cpp
    platform/linux/wincompat.cpp
    platform/linux/Audio_Linux.cpp
)

add_executable(carnivores_gl ${ENGINE_SOURCES})
target_compile_definitions(carnivores_gl PRIVATE _gl _linux)
target_include_directories(carnivores_gl PRIVATE
    engine
    platform/linux/compat
    platform/linux/third_party
    ${SDL2_INCLUDE_DIRS})
if(DEFINED CARN_SYSROOT)
    # usr/include/aarch64-linux-gnu holds Debian's multiarch-split
    # headers (e.g. SDL2/_real_SDL_config.h behind SDL2/SDL_config.h).
    target_include_directories(carnivores_gl PRIVATE
        ${CARN_SYSROOT}/usr/include
        ${CARN_SYSROOT}/usr/include/aarch64-linux-gnu)
    # Linker search path (find_library roots don't add -L by
    # themselves, and pkg-config may drop the sysroot -L).
    target_link_directories(carnivores_gl PRIVATE
        ${CARN_SYSROOT}/usr/lib/aarch64-linux-gnu)
    # The sysroot libSDL2.so references its own deps (pulse, wayland,
    # xkbcommon...) which may not all be present; resolve what is
    # here via rpath-link and tolerate the rest (the device system
    # libraries provide them at runtime).
    target_link_options(carnivores_gl PRIVATE
        -Wl,--allow-shlib-undefined
        -Wl,-rpath-link,${CARN_SYSROOT}/usr/lib/aarch64-linux-gnu
        -static-libgcc -static-libstdc++)
endif()
target_link_libraries(carnivores_gl PRIVATE ${SDL2_LIBRARIES} ${CARN_GL_LIB} pthread dl m)
target_compile_options(carnivores_gl PRIVATE
    -fpermissive -Wno-unknown-pragmas -w)
# Route raw fopen() calls through the path-translating wrapper in
# wincompat.cpp (engine data paths use backslashes / mixed case).
target_link_options(carnivores_gl PRIVATE -Wl,--wrap=fopen)

# Launcher menu (CarnivoresMenu) - same compat layer. GUI.cpp is not
# part of the Windows build either (dead file). menu/Audio.cpp (the
# A_SOFT.DLL loader) is replaced by the native OpenAL backend.
set(MENU_SOURCES
    menu/Hunt2.cpp
    menu/Menu.cpp
    menu/NetCode.cpp
    menu/Resources.cpp
)
add_executable(CarnivoresMenu ${MENU_SOURCES} platform/linux/wincompat.cpp platform/linux/Audio_Linux.cpp)
target_compile_definitions(CarnivoresMenu PRIVATE _linux _gl)
target_include_directories(CarnivoresMenu PRIVATE
    menu
    engine
    platform/linux/compat
    platform/linux/third_party
    ${SDL2_INCLUDE_DIRS})
if(DEFINED CARN_SYSROOT)
    target_include_directories(CarnivoresMenu PRIVATE
        ${CARN_SYSROOT}/usr/include
        ${CARN_SYSROOT}/usr/include/aarch64-linux-gnu)
    target_link_directories(CarnivoresMenu PRIVATE
        ${CARN_SYSROOT}/usr/lib/aarch64-linux-gnu)
    target_link_options(CarnivoresMenu PRIVATE
        -Wl,--allow-shlib-undefined
        -Wl,-rpath-link,${CARN_SYSROOT}/usr/lib/aarch64-linux-gnu
        -static-libgcc -static-libstdc++)
endif()
target_link_libraries(CarnivoresMenu PRIVATE ${SDL2_LIBRARIES} ${CARN_GL_LIB} pthread dl m)
# The menu's audio loader dlopens A_SOFT and resolves symbols from the
# executable itself (native OpenAL backend) via RTLD_DEFAULT.
target_link_options(CarnivoresMenu PRIVATE -Wl,--export-dynamic -Wl,--wrap=fopen)
target_compile_options(CarnivoresMenu PRIVATE -fpermissive -Wno-unknown-pragmas -w)
set_target_properties(CarnivoresMenu PROPERTIES CXX_STANDARD 17)
