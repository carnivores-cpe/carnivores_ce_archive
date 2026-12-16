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
# Result (PortMaster layout):
#   dist-r36h/Carnivores 2.sh      launcher (ports/ root)
#   dist-r36h/carn2/               game: executables, lib/, HUNTDAT,
#                                  gamelist.xml + icon.png (from meta/)
# Libs are real files (no symlinks - SD cards do not support them).
# Copy the CONTENTS of dist-r36h/ into roms/ports/ on the SD card.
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
[ -e "$SYSLIB/libSDL2.so" ] && [ -e "$SYSLIB/libpulse.so.0" ] && [ -e "$SYSLIB/libffi.so.8" ] && [ -e "$SYSROOT/usr/include/GLES3/gl3.h" ] && need_download=0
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
            libffi8:arm64 libx11-6:arm64 libxext6:arm64 libxfixes3:arm64 \
            libxrender1:arm64 libxcb1:arm64 \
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
# Layout (PortMaster style):
#   dist-r36h/Carnivores 2.sh   <- launcher, at ports/ root
#   dist-r36h/carn2/            <- game: binaries, lib/, HUNTDAT, meta
GAME_DIR="$OUT_DIR/carn2"
mkdir -p "$GAME_DIR/lib"
cp "$BUILD_DIR/carnivores_gl" "$BUILD_DIR/CarnivoresMenu" "$GAME_DIR/"

# Bundled runtime libs (used via LD_LIBRARY_PATH in the launcher).
# SD cards (FAT32/exFAT) do NOT support symlinks, so libs are copied
# dereferenced (real file content) under their SONAME names.
# The full DT_NEEDED closure of libSDL2/libopenal is walked so
# transitive deps (e.g. libpulsecommon-*.so of libpulse) are bundled
# too. System/GPU driver libs stay out: libc, libstdc++ (static),
# libdrm/libgbm/EGL/GLES (device GPU stack must provide those).
READELF="$(command -v aarch64-linux-gnu-readelf || command -v readelf || true)"
declare -A seen_lib=()
queue="libSDL2-2.0.so.0 libopenal.so.1"
while [ -n "$queue" ]; do
    next=""
    for soname in $queue; do
        case "$soname" in
            libc.so.*|libm.so.*|libdl.so.*|libpthread.so.*|librt.so.*|ld-linux*.so*|libgcc_s.so.*|libstdc++.so.*) continue ;;
            libdrm.so.*|libgbm.so.*|libEGL.so.*|libGLESv*.so.*) continue ;;
        esac
        [ -n "${seen_lib[$soname]:-}" ] && continue
        seen_lib[$soname]=1
        # Do NOT bundle libSDL2 itself: the device's own SDL2 build
        # (tuned for its KMSDRM/Panfrost stack) must be used; the
        # noble-built copy fails GBM/EGL window creation there.
        # Its dependencies are still walked and bundled below.
        src="$SYSLIB/$soname"
        if [ ! -e "$src" ]; then
            # Some libs live in subdirs (e.g. pulseaudio/libpulsecommon-*.so)
            src="$(find "$SYSLIB" -maxdepth 2 -name "$soname" 2>/dev/null | head -1)"
        fi
        if [ -z "$src" ] || [ ! -e "$src" ]; then
            echo "AVISO: dependencia $soname nao encontrada no sysroot"
            continue
        fi
        if [ "$soname" != "libSDL2-2.0.so.0" ]; then
            cp -L "$src" "$GAME_DIR/lib/$soname" || true
        fi
        if [ -n "$READELF" ]; then
            deps="$($READELF -d "$src" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | tr '\n' ' ')"
            next="$next $deps"
        fi
    done
    queue="$next"
done
log "Libs empacotadas ($(ls "$GAME_DIR/lib" | wc -l) arquivos):"
ls "$GAME_DIR/lib" | sed 's/^/    /'

# Closure check: list DT_NEEDED of the binaries + bundled libs that
# are neither in lib/ nor provided by the device system/GPU stack.
if [ -n "$READELF" ]; then
    missing=""
    for f in "$GAME_DIR/carnivores_gl" "$GAME_DIR/CarnivoresMenu" "$GAME_DIR"/lib/*; do
        [ -f "$f" ] || continue
        for need in $($READELF -d "$f" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'); do
            case "$need" in
                libc.so.*|libm.so.*|libdl.so.*|libpthread.so.*|librt.so.*|ld-linux*.so*|libgcc_s.so.*|libstdc++.so.*|libdrm.so.*|libgbm.so.*|libEGL.so.*|libGLESv*.so.*) continue ;;
            esac
            [ -e "$GAME_DIR/lib/$need" ] || missing="$missing $need"
        done
    done
    missing="$(echo $missing | tr ' ' '\n' | sort -u | grep -v '^$' | tr '\n' ' ')"
    if [ -n "${missing// }" ]; then
        log "Dependencias nao empacotadas (o aparelho precisa fornece-las):$missing"
    else
        log "Fechamento de dependencias OK"
    fi
fi

log "Copiando HUNTDAT ($HUNTDAT_SRC)..."
command -v rsync >/dev/null 2>&1 && RSYNC="rsync -aL" || RSYNC="cp -aL"
if [ "$RSYNC" = "rsync -aL" ]; then
    $RSYNC "$HUNTDAT_SRC/" "$GAME_DIR/HUNTDAT/"
else
    mkdir -p "$GAME_DIR/HUNTDAT"
    cp -aL "$HUNTDAT_SRC/." "$GAME_DIR/HUNTDAT/"
fi

# Frontend metadata (gamelist points at ../Carnivores 2.sh, and the
# icon lives next to the gamelist inside carn2/).
if [ -d "$REPO/meta" ]; then
    cp "$REPO/meta/gamelist.xml" "$GAME_DIR/" 2>/dev/null || true
    cp "$REPO/meta/icon.png" "$GAME_DIR/" 2>/dev/null || true
    log "meta/ copiado para carn2/ (gamelist.xml, icon.png)"
else
    log "AVISO: pasta meta/ nao encontrada (pacote sem gamelist/icon)"
fi

cat > "$OUT_DIR/Carnivores 2.sh" <<'EOF'
#!/bin/bash
# PORTMASTER: Carnivores 2.sh
# Carnivores CE - port nativo ARM64 (OpenGL ES + KMSDRM, SDL2 gamepad)
# Controles completos do gamepad: ver README-R36H.md na raiz do repo.
# Este port le o controle direto via SDL (sem teclado/mouse), por
# isso o gptokeyb e encerrado abaixo para nao traduzir botoes 2x.

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
GAMEDIR="$SCRIPT_DIR/carn2"
cd "$GAMEDIR" || exit 1
export GAMEDIR="$GAMEDIR"
export CONFDIR="$GAMEDIR"
export SAVEDIR="$GAMEDIR"

# --- log (padrao PortMaster: tudo em log.txt na pasta do jogo) ---
LOGFILE="$GAMEDIR/log.txt"
exec > >(tee -a "$LOGFILE") 2>&1
echo "=================================================="
echo "Carnivores 2 (port R36H) - $(date '+%Y-%m-%d %H:%M:%S')"
echo "Pasta: $GAMEDIR"
echo "SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-<sondagem automatica no shim>}"
echo "WAYLAND_DISPLAY=${WAYLAND_DISPLAY:-} DISPLAY=${DISPLAY:-} XDG_SESSION_TYPE=${XDG_SESSION_TYPE:-}"
echo "Usuario: $(id -un 2>/dev/null) /dev/dri: $(ls /dev/dri 2>/dev/null | tr '\n' ' ')"

# --- ambiente de video/audio ---
# Nao forcamos kmsdrm: o shim sonda wayland/x11/kmsdrm na subida e
# usa o primeiro que conseguir criar janela (em sessoes com
# compositor weston/X11 o kmsdrm direto falha por DRM ocupado).
# So escolhemos aqui quando nao ha sessao grafica detectavel.
if [ -z "${SDL_VIDEODRIVER:-}" ]; then
    if [ -n "${WAYLAND_DISPLAY:-}" ]; then
        export SDL_VIDEODRIVER=wayland
    elif [ -n "${DISPLAY:-}" ]; then
        export SDL_VIDEODRIVER=x11
    else
        export SDL_VIDEODRIVER=kmsdrm
    fi
fi
export SDL_AUDIODRIVER="${SDL_AUDIODRIVER:-pulse}"
export LD_LIBRARY_PATH="$GAMEDIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

# --- gamepad: mapping SDL do GO-Super Gamepad (padrao PortMaster) ---
# Os ports recebem o mapping do controle via SDL_GAMECONTROLLERCONFIG
# (o control.txt do PortMaster gera isso de get_controls). Aqui o
# alvo e fixo (R36H), entao exportamos a linha do GO-Super Gamepad:
# back/select=b12, start=b13, guide=b16, dpad=b8..b11. Alguns
# firmwares entregam um mapping SDL truncado (para no D-pad, sem
# Start/Select); nesses casos o shim do jogo reconstroi o mapping
# a partir da GUID real do aparelho antes de abrir o controle.
export SDL_GAMECONTROLLERCONFIG="${SDL_GAMECONTROLLERCONFIG:-190000004b4800000011000000010000,GO-Super Gamepad,platform:Linux,a:b0,b:b1,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b7,dpup:b8,dpdown:b9,dpleft:b10,dpright:b11,back:b12,start:b13,leftstick:b14,rightstick:b15,guide:b16,leftx:a0,lefty:a1,rightx:a2,righty:a3,}"

# --- controles: nativos via SDL, dispensa o gptokeyb ---
pkill -f gptokeyb 2>/dev/null || true
pkill -x carnivores_gl 2>/dev/null || true

# --- governor de CPU em performance durante o jogo (best effort) ---
GOV_FILE=/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
GOV_OLD=""
if [ -w "$GOV_FILE" ]; then
    GOV_OLD="$(cat "$GOV_FILE" 2>/dev/null || true)"
    echo performance > "$GOV_FILE" 2>/dev/null || true
fi
restore_governor() {
    if [ -n "$GOV_OLD" ] && [ -w "$GOV_FILE" ]; then
        echo "$GOV_OLD" > "$GOV_FILE" 2>/dev/null || true
    fi
}
trap restore_governor EXIT

echo "Iniciando CarnivoresMenu (launcher)..."
./CarnivoresMenu "$@"
CODE=$?
echo "CarnivoresMenu encerrou com codigo $CODE"
exit "$CODE"
EOF
chmod +x "$OUT_DIR/Carnivores 2.sh"

# SD cards (FAT32/exFAT) do not support symlinks: replace any link
# left in the package with a real copy of its target.
while IFS= read -r link; do
    target="$(readlink -f "$link" || true)"
    if [ -n "$target" ] && [ -e "$target" ]; then
        rm -f "$link"
        cp -L "$target" "$link"
    fi
done < <(find "$OUT_DIR" -type l)
if find "$OUT_DIR" -type l | grep -q .; then
    die "symlinks restantes no pacote (cartao SD nao suporta): remova manualmente"
fi

log "Pacote pronto:"
du -sh "$OUT_DIR"
ls -la "$OUT_DIR"
echo "--- carn2/ ---"
ls "$OUT_DIR/carn2"
cat <<'EOF'

Copie o CONTEUDO de dist-r36h/ para roms/ports/ no cartao
(fica: ports/Carnivores 2.sh + ports/carn2/...) e rode:

    "./Carnivores 2.sh"

Controles do gamepad e detalhes em README-R36H.md.
EOF
