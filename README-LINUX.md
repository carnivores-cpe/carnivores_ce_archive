# Carnivores CE — Linux build

Native 64-bit Linux port of the OpenGL engine build and the
CarnivoresMenu launcher, via a Win32 compatibility layer over SDL2
(`platform/linux/`). The Windows build is unchanged.

## Dependencies

Runtime/build-time packages (Debian/Ubuntu names):

- `gcc` / `g++`, `cmake`
- `libsdl2-dev` (window, input, OpenGL context)
- `libgl-dev` (OpenGL headers; Mesa runtime usually already present)
- `libopenal1` (audio backend, loaded at runtime via dlopen — the
  `-dev` package is **not** required to build; without the runtime
  library the game simply runs silent)
- `fonts-dejavu-core` (DejaVu Sans used for in-game/menu text when
  present; the game logs and continues without it)

```sh
sudo apt install build-essential cmake libsdl2-dev libgl-dev libopenal1 fonts-dejavu-core
```

## Build

```sh
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux -j
```

Produces `build-linux/carnivores_gl` (game) and
`build-linux/CarnivoresMenu` (launcher).

## Run

The binaries expect the original Carnivores 2 data (`HUNTDAT/`) in
the executable directory — the engine `chdir`s there at startup.
Copy or symlink your data next to the binaries, e.g.:

```sh
cd build-linux
ln -s /path/to/your/HUNTDAT HUNTDAT
./CarnivoresMenu            # launcher (register, options, hunt setup)
# or launch the game directly:
./carnivores_gl reg=0 prj=huntdat/areas/area1 din=1 wep=1 dtm=1 -window
```

## How it works

- `platform/linux/compat/windows.h` — Win32/GDI/kernel API subset
  declared with Win32 sizes (`DWORD`/`LONG` stay 32-bit), implemented
  in `platform/linux/wincompat.cpp` over SDL2 + POSIX: SDL events are
  translated to Win32 messages (`WM_KEYDOWN`, `WM_MOUSEMOVE`, …) so
  the engine/menu message loops run unchanged; GDI text is rasterized
  with stb_truetype + DejaVu into the same 16-bit DIB the renderer
  already presents as an overlay; file opens translate `\` → `/` and
  resolve case-insensitively (data was authored for FAT/NTFS), also
  for raw `fopen` calls via `-Wl,--wrap=fopen`.
- `platform/linux/Audio_Linux.cpp` — OpenAL backend for the
  `A_SOFT.DLL` API (voices, 3D positioning, ambient loops), loaded
  with dlopen; silent fallback when libopenal is absent.
- The OpenGL renderer (`engine/CE_RenderGL.cpp`) is shared; WGL
  calls map to SDL_GL in the shim.

## Known limitations

- **Fullscreen**: the game goes exclusive-desktop fullscreen when
  Windowed is off, letterboxed to the 1024×768 (or 800×600)
  logical picture; there is no true display-mode switch to lower
  resolutions. Exiting a hunt returns cleanly to the menu.
- **Save files**: the trophy format is all 4-byte fields, so the
  64-bit layout is byte-identical to the 32-bit Windows one
  (1672 bytes) and Windows saves load as-is. Both binaries also
  size-check the file and fall back to defaults on a mismatch.
- Mouse look during gameplay uses SDL relative mouse mode (engaged
  via the engine's cursor clip); menus use absolute positioning.
  Cursor warps under XWayland proved unreliable (ignored or
  duplicated echoes), so gameplay never warps.
- The menu's legacy `waveOut` diagnostic probe is stubbed; menu
  music/clicks go through the OpenAL backend as on Windows.
- Software/Direct3D renderers remain Windows-only (`_soft`/`_d3d`
  builds); Linux uses the OpenGL renderer.
