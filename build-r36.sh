#!/usr/bin/env bash
# Build Carnivores CE for the R36H (ARM64 / OpenGL ES / KMSDRM) on an
# x86-64 Linux PC and assemble a ready-to-copy package folder.
#
# Usage:
#   ./build-r36.sh
#
# Environment overrides:
#   CARN_SYSROOT   where the ARM64 sysroot lives (default ~/arm64-sysroot)
#   CARN_HUNTDAT   path to your HUNTDAT folder (auto-detected otherwise)
#   BUILD_DIR      build directory          (default build-arm64)
#   OUT_DIR        package output directory (default dist-r36h)
#
# Result: dist-r36h/ with both executables, bundled SDL2/OpenAL libs,
# the HUNTDAT data and a run.sh launcher. Copy the whole folder to
# the console's SD card and run ./run.sh there.
set -euo pipefail

cd "$(dirname "$0")"
REPO="$PWD"
SYSROOT="${CARN_SYSROOT:-$HOME/arm64-sysroot}"
BUILD_DIR="${BUILD_DIR:-build-arm64}"
OUT_DIR="${OUT_DIR:-dist-r36h}"

log() { echo "==> $*"; }
die() { echo "ERRO: $*" >&2; exit 1; }

SUDO=""
[ "$(id -u)" -ne 0 ] && SUDO=sudo

# ---------------------------------------------------------------- deps
if ! command -v aarch64-linux-gnu-g++ >/dev/null 2>&1; then
    log "Installando cross-compiler ARM64 (primeira vez demora)..."
    $SUDO dpkg --add-architecture arm64 || true
    $SUDO apt-get update
    $SUDO apt-get install -y gcc-aarch64-linux-gnu g++-aarch64-linux-gnu cmake pkg-config
fi
command -v cmake >/dev/null || die "cmake nao encontrado; instale com: sudo apt install cmake"

# ---------------------------------------------------------------- sysroot
SYSLIB="$SYSROOT/usr/lib/aarch64-linux-gnu"
need_download=1
[ -e "$SYSLIB/libSDL2.so" ] && [ -e "$SYSLIB/libpulse.so.0" ] && [ -e "$SYSROOT/usr/include/GLES3/gl3.h" ] && need_download=0
if [ "$need_download" = 1 ]; then
    log "Baixando bibliotecas ARM64 para $SYSROOT ..."
    mkdir -p "$SYSROOT"
    (
        cd "$SYSROOT"
        # One at a time, tolerating name differences across
        # Ubuntu/Debian versions (Mesa dev split varies).
        for pkg in \
            libsdl2-2.0-0:arm64 libsdl2-dev:arm64 \
            libopenal1:arm64 libdrm2:arm64 libgbm1:arm64 libegl1:arm64 \
            libpulse0:arm64 libxcursor1:arm64 libxi6:arm64 libxrandr2:arm64 \
            libxss1:arm64 libwayland-client0:arm64 libwayland-cursor0:arm64 \
            libwayland-egl1:arm64 libxkbcommon0:arm64 libdecor-0-0:arm64 \
            libdbus-1-3:arm64 libasound2t64:arm64 libasound2:arm64 \
            libgles2:arm64 libgles2-mesa-dev:arm64 libgles-dev:arm64 \
            libgl1-mesa-dev:arm64 libegl1-mesa-dev:arm64 libgl-dev:arm64; do
            apt-get download "$pkg" || echo "AVISO: pacote $pkg nao baixado (seguindo)"
        done
        for f in *.deb; do [ -e "$f" ] && dpkg-deb -x "$f" .; done
        rm -f ./*.deb
    )
fi
# The dev symlink libGLESv2.so sometimes only ships in -dev packages
# that may be named differently; if only the runtime lib came down,
# create the symlink ourselves so find_library/link succeed.
if [ ! -e "$SYSLIB/libGLESv2.so" ]; then
    for cand in "$SYSLIB"/libGLESv2.so.2*; do
        if [ -e "$cand" ]; then
            ln -sf "$(basename "$cand")" "$SYSLIB/libGLESv2.so"
            break
        fi
    done
fi
[ -e "$SYSLIB/libSDL2.so" ] || die "libSDL2 do sysroot nao encontrada em $SYSLIB"
if [ ! -e "$SYSLIB/libGLESv2.so" ]; then
    log "Arquivos GLES encontrados no sysroot:"
    find "$SYSROOT" \( -name 'libGLES*' -o -name 'gl3.h' \) 2>/dev/null | head -20
    die "libGLESv2 nao encontrada em $SYSLIB (nenhum pacote Mesa baixou)"
fi
[ -e "$SYSROOT/usr/include/GLES3/gl3.h" ] || die "GLES3/gl3.h nao encontrado em $SYSROOT/usr/include (headers Mesa nao baixaram)"
log "Sysroot ARM64 OK ($SYSROOT)"

# ---------------------------------------------------------------- build
log "Compilando para ARM64 (CARN_GLES ativo)..."
export PKG_CONFIG_LIBDIR="$SYSLIB/pkgconfig"
export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
cmake -S . -B "$BUILD_DIR" \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-aarch64-linux-gnu.cmake \
    -DCARN_SYSROOT="$SYSROOT" \
    -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" -j"$(nproc)"

log "Verificando os binarios:"
file "$BUILD_DIR/carnivores_gl" "$BUILD_DIR/CarnivoresMenu"
file "$BUILD_DIR/carnivores_gl" | grep -qi "aarch64" \
    || die "carnivores_gl NAO e ARM aarch64 - abortando"
file "$BUILD_DIR/CarnivoresMenu" | grep -qi "aarch64" \
    || die "CarnivoresMenu NAO e ARM aarch64 - abortando"

# ---------------------------------------------------------------- HUNTDAT
HUNTDAT_SRC="${CARN_HUNTDAT:-}"
if [ -z "$HUNTDAT_SRC" ]; then
    for cand in \
        "$REPO/artifacts/Windows-x86/HUNTDAT" \
        "$REPO/HUNTDAT" \
        "$REPO/build-linux/HUNTDAT" \
        "$REPO/build-arm64/HUNTDAT"; do
        if [ -d "$cand" ]; then HUNTDAT_SRC="$cand"; break; fi
    done
fi
[ -n "$HUNTDAT_SRC" ] && [ -d "$HUNTDAT_SRC" ] \
    || die "Pasta HUNTDAT nao encontrada. Copie seu HUNTDAT para ./HUNTDAT ou rode com CARN_HUNTDAT=/caminho/do/HUNTDAT"

# ---------------------------------------------------------------- package
log "Montando pacote em $OUT_DIR ..."
rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR/lib"
cp "$BUILD_DIR/carnivores_gl" "$BUILD_DIR/CarnivoresMenu" "$OUT_DIR/"

# Bundled runtime libs (used via LD_LIBRARY_PATH in run.sh). The
# device's own libdrm/libgbm/GPU drivers are still required.
for lib in libSDL2-2.0.so.0* libopenal.so.1* libpulse*.so* libXcursor*.so* \
           libXi*.so* libXrandr*.so* libXss*.so* libwayland*.so* \
           libxkbcommon*.so* libdecor*.so* libasound*.so*; do
    # shellcheck disable=SC2086
    cp -a $SYSLIB/$lib "$OUT_DIR/lib/" 2>/dev/null || true
done

log "Copiando HUNTDAT ($HUNTDAT_SRC)..."
command -v rsync >/dev/null 2>&1 && RSYNC="rsync -aL" || RSYNC="cp -aL"
if [ "$RSYNC" = "rsync -aL" ]; then
    $RSYNC "$HUNTDAT_SRC/" "$OUT_DIR/HUNTDAT/"
else
    mkdir -p "$OUT_DIR/HUNTDAT"
    cp -aL "$HUNTDAT_SRC/." "$OUT_DIR/HUNTDAT/"
fi

cat > "$OUT_DIR/run.sh" <<'EOF'
#!/bin/sh
# Carnivores CE - launcher para o R36H (KMSDRM + OpenGL ES)
cd "$(dirname "$0")"
export SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-kmsdrm}"
export LD_LIBRARY_PATH="$PWD/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec ./CarnivoresMenu "$@"
EOF
chmod +x "$OUT_DIR/run.sh"

log "Pacote pronto:"
du -sh "$OUT_DIR"
ls -la "$OUT_DIR"
cat <<'EOF'

Copie TODA a pasta dist-r36h/ para o cartao do console e rode:

    ./run.sh

Controles do gamepad e detalhes em README-R36H.md.
EOF
