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
target_link_libraries(carnivores_gl PRIVATE ${SDL2_LIBRARIES} GL pthread dl m)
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
target_link_libraries(CarnivoresMenu PRIVATE ${SDL2_LIBRARIES} GL pthread dl m)
# The menu's audio loader dlopens A_SOFT and resolves symbols from the
# executable itself (native OpenAL backend) via RTLD_DEFAULT.
target_link_options(CarnivoresMenu PRIVATE -Wl,--export-dynamic -Wl,--wrap=fopen)
target_compile_options(CarnivoresMenu PRIVATE -fpermissive -Wno-unknown-pragmas -w)
set_target_properties(CarnivoresMenu PROPERTIES CXX_STANDARD 17)
