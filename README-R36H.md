# Carnivores CE — R36H (ARM64 / OpenGL ES / KMSDRM)

Native ARM64 build for handhelds like the **R36H** (Rockchip RK3566,
Mali-G52, 640×480 panel): no X11/Wayland — SDL2's KMSDRM video
driver drives the display directly, rendering uses OpenGL ES 3.0,
audio uses the OpenAL backend, and **all input goes through the
gamepad** (there is no keyboard or mouse on the device).

## Building

### On the device (native)

You need an aarch64 toolchain plus SDL2 (built with the KMSDRM and
OpenGL ES drivers), OpenGL ES headers, and SDL2/pkg-config:

```sh
cmake -S . -B build-arm64 -DCMAKE_BUILD_TYPE=Release
cmake --build build-arm64 -j
```

`CARN_GLES` is enabled automatically for `aarch64` targets. The
same flag can be forced on a desktop with Mesa (`-DCARN_GLES=ON`)
to test the ES renderer anywhere.

### Cross-compiling

With an aarch64 sysroot that contains SDL2 (KMSDRM build) and
GLES headers:

```sh
cmake -S . -B build-arm64 \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-aarch64-linux-gnu.cmake \
    -DCARN_SYSROOT=/path/to/sysroot
PKG_CONFIG_LIBDIR=$CARN_SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig \
PKG_CONFIG_SYSROOT_DIR=$CARN_SYSROOT \
    cmake --build build-arm64 -j
```

## Running

Copy/symlink the original `HUNTDAT` next to the binaries, then:

```sh
cd build-arm64
SDL_VIDEODRIVER=kmsdrm ./CarnivoresMenu
```

The packaged build (`./build-r36.sh` on the PC) produces a
`dist-r36h/` folder in PortMaster layout — copy its **contents**
into `roms/ports/` on the SD card:

```
roms/ports/Carnivores 2.sh   <- launcher (logs to carn2/log.txt,
                                performance governor, kills the
                                gptokeyb translator since this
                                port reads the gamepad via SDL)
roms/ports/carn2/            <- game: CarnivoresMenu, carnivores_gl,
                                lib/ (bundled runtime libs, real
                                files — no symlinks), HUNTDAT/,
                                gamelist.xml + icon.png (from meta/)
```

The gamelist's `<path>../Carnivores 2.sh</path>` matches this
layout, so the theme/frontend picks the port up directly.

The launcher starts the game for you (HUNT button). If your SDL2
build auto-selects KMSDRM when `DISPLAY`/`WAYLAND_DISPLAY` are
unset, the env var is optional. Audio needs `libopenal.so.1` at
runtime; without it the game runs silent (logged at startup).

## Controls (gamepad)

Menus are driven by a virtual cursor; gameplay uses the sticks
directly. Start = Esc, Select = map, and **Start+Select together
quits the game** (the standard PortMaster chord).

The R36H pad is a "GO-Super Gamepad". Some firmwares ship an SDL
controller mapping that stops at the D-pad, leaving Start/Select
disconnected (`SDL_CONTROLLER_BUTTON_START` never fires) — this
is why other PortMaster ports don't read raw button indices:
the launcher exports the full GO-Super mapping via
`SDL_GAMECONTROLLERCONFIG` (`back/select=b12, start=b13`), and
the shim additionally rebuilds that mapping from the device's
real SDL GUID before opening the pad, with a device-scoped raw
fallback (Start=13, Select=12) only for this exact pad name.
Raw indices are never guessed on other pads (there, b8/b9 are
the D-pad Up/Down buttons).

| Input            | Menus              | Gameplay                    |
|------------------|--------------------|-----------------------------|
| Left stick       | Move cursor        | WASD move (full tilt = sprint) |
| Right stick      | Move cursor        | Look (turn/pitch)           |
| D-pad            | Move cursor        | Look up/down/turn           |
| A                | Click / type key   | Jump (+ confirms dialogs)   |
| B                | Right-click        | Crouch (Ctrl) / cancel dialog |
| X                | On-screen keyboard | Call the dino (Alt)         |
| Y                | Enter              | Binoculars (restart hunt right after Esc) |
| RT               | Click              | Fire                        |
| LT               | Right-click        | Draw/stow + aim (hold)      |
| LB / RB          | —                  | Cycle weapons 1–6           |
| Start            | Enter              | Esc (exit dialog)           |
| Select           | Tab                | Map (Tab)                   |

Typing a profile name: press **X** in the menus to open the
on-screen keyboard, navigate with the d-pad/left stick, **A** to
type, **B** for backspace.

## Notes & limitations

- The renderer is the OpenGL ES 3.0 backend of the shared
  `CE_RenderGL.cpp` (shader-based batching, CPU projection),
  letterboxed to the panel. It is the same code verified on
  desktop Mesa ES; on-device GPU performance depends on the
  Panfrost/closed driver quality — lower ViewRange/Density in
  Options if the frame rate is low.
- The 1024×768 logical menu is scaled to fit the 640×480 panel;
  text is small but legible. Cursor coordinates round-trip
  through the same fit transform.
- First launch skips profile registration: a profile named after
  the Linux `$USER` is created automatically (handheld builds).
- The in-game debug console (`~`) has no gamepad equivalent.
- There is no analog sprint toggle: pushing the left stick to
  full tilt sprints (and releasing it walks), mirroring Shift.
- Saves (`trophyXX.sav`, 1672 bytes) are layout-identical to the
  Windows/x86-64 builds.
