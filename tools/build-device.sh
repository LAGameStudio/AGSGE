#!/bin/sh
# build-device.sh - cross-compile gsgrun and carts for GameStation Go (ARMv7 hard-float).
#
#   tools/build-device.sh [OUT_DIR] [cart.c ...]
#       One cart per .c file. Default carts: examples/hello/hello.c and examples/lumen/lumen.c.
#   tools/build-device.sh --cart NAME [-I DIR]... [-D DEF]... OUT_DIR src.c [src.c ...]
#       One cart named NAME from several C files (gsgsim "Export for Go" uses this form).
#
#   --key-mode N|keep   firmware key mode the cart's launcher selects (default: the
#       cart's own "gsg:key-mode N" line, else 12). See docs/INPUT-MODES.md.
#
# Output: OUT_DIR/gsgrun, OUT_DIR/<cart>.so, OUT_DIR/run-<cart>.sh, OUT_DIR/gsg-leds.txt
#
# Needs: arm-linux-gnueabihf-gcc (Debian/Ubuntu: gcc-arm-linux-gnueabihf), curl.
# Fetches once into GSG_CACHE (default .gsg-cache/ in this repository): glibc 2.23
# sysroot (tools/make-sysroot.sh) and SDL 2.30.9 headers. Binaries link against
# firmware libSDL2-2.0.so.0 at run time and require only GLIBC_2.4..2.7 symbols,
# so they start on device firmware.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
CROSS=${CROSS:-arm-linux-gnueabihf-}
CC=${CROSS}gcc

NL='
'
CART_NAME=
KEY_MODE=
EXTRA_FLAGS=   # newline separated, so include paths may contain spaces
while [ $# -gt 0 ]; do
    case "$1" in
        --cart) CART_NAME=$2; shift 2 ;;
        --key-mode) KEY_MODE=$2; shift 2 ;;
        -I|-D) EXTRA_FLAGS="$EXTRA_FLAGS$NL$1$2"; shift 2 ;;
        -I*|-D*) EXTRA_FLAGS="$EXTRA_FLAGS$NL$1"; shift ;;
        --) shift; break ;;
        *) break ;;
    esac
done
OUT=${1:-$ROOT/build-device}
[ $# -gt 0 ] && shift

if ! command -v "$CC" >/dev/null 2>&1; then
    echo "error: $CC not found. Install it with: sudo apt install gcc-arm-linux-gnueabihf binutils-arm-linux-gnueabihf curl" >&2
    exit 3
fi
case "$KEY_MODE" in
    ''|keep) ;;
    *[!0-9]*) echo "error: --key-mode must be a number or keep" >&2; exit 2 ;;
esac
case "$CART_NAME" in
    *[!A-Za-z0-9_-]*) echo "error: cart name '$CART_NAME' may only use letters, digits, - and _" >&2; exit 2 ;;
esac
if [ -n "$CART_NAME" ] && [ $# -eq 0 ]; then
    echo "error: --cart $CART_NAME needs at least one source file" >&2; exit 2
fi
for c in "$@"; do
    case "$c" in
        *.c) [ -f "$c" ] || { echo "error: source not found: $c" >&2; exit 2; } ;;
        *) echo "error: $c is not a C source; device carts are built from C (see docs/SDK.md)" >&2; exit 2 ;;
    esac
done

CACHE=${GSG_CACHE:-$ROOT/.gsg-cache}
mkdir -p "$OUT" "$CACHE"
OUT=$(cd "$OUT" && pwd)

[ -d "$CACHE/sysroot" ] || sh "$ROOT/tools/make-sysroot.sh" "$CACHE/sysroot"
S=$CACHE/sysroot
if [ ! -f "$CACHE/sdl2/SDL.h" ]; then
    echo "fetch SDL2 headers"
    curl -fsSL -o "$CACHE/sdl.tgz" https://github.com/libsdl-org/SDL/releases/download/release-2.30.9/SDL2-2.30.9.tar.gz
    echo "24b574f71c87a763f50704bbb630cbe38298d544a1f890f099a4696b1d6beba4  $CACHE/sdl.tgz" | sha256sum -c - >/dev/null
    mkdir -p "$CACHE/sdl2"
    tar -xzf "$CACHE/sdl.tgz" -C "$CACHE" SDL2-2.30.9/include
    cp "$CACHE"/SDL2-2.30.9/include/*.h "$CACHE/sdl2/"
    rm -rf "$CACHE/sdl.tgz" "$CACHE/SDL2-2.30.9"
fi

ARCH="-march=armv7-a -mfloat-abi=hard -mfpu=neon"
GCCINC=$($CC -print-file-name=include)
CRTBS=$($CC -print-file-name=crtbeginS.o)
CRTES=$($CC -print-file-name=crtendS.o)
LIBGCC=$($CC -print-libgcc-file-name)

# cc_obj SRC OBJ [extra flags]: compile against the old sysroot. Paths may contain spaces.
cc_obj() {
    src=$1 obj=$2
    shift 2
    # shellcheck disable=SC2086
    $CC $ARCH -O2 -std=gnu99 -Wall -Wextra -nostdinc -isystem "$GCCINC" -isystem "$S/usr/include" \
        -I"$ROOT/include" "$@" -c "$src" -o "$obj"
}
# Stub libSDL2 so the linker records DT_NEEDED libSDL2-2.0.so.0; firmware provides the real one.
STUB=$CACHE/sdlstub
mkdir -p "$STUB"
cc_obj "$ROOT/src/device/gsgrun.c" "$STUB/gsgrun.o" -DSDL_MAIN_HANDLED -I"$CACHE/sdl2"
${CROSS}nm -u "$STUB/gsgrun.o" | awk '/ SDL_/{print "void " $2 "(void){}"}' > "$STUB/stub.c"
$CC $ARCH -shared -nostdlib -o "$STUB/libSDL2.so" -Wl,-soname,libSDL2-2.0.so.0 "$STUB/stub.c"

$CC $ARCH -pie -nostdlib "$S/usr/lib/Scrt1.o" "$S/usr/lib/crti.o" "$CRTBS" "$STUB/gsgrun.o" \
    -L"$STUB" -lSDL2 -L"$S/usr/lib" -ldl "-L$S/usr/lib" -lc "$LIBGCC" "$S/usr/lib/libc_nonshared.a" "$CRTES" \
    "$S/usr/lib/crtn.o" "-Wl,-rpath-link,$S/usr/lib" \
    -Wl,--dynamic-linker=/lib/ld-linux-armhf.so.3 -o "$OUT/gsgrun"
echo "built $OUT/gsgrun"

# build_cart NAME SRCS: compile each newline-separated source, link one NAME.so, write run-NAME.sh.
build_cart() {
    name=$1 srcs=$2
    objdir=$STUB/obj-$name
    rm -rf "$objdir"
    mkdir -p "$objdir"
    n=0
    old_ifs=$IFS
    IFS=$NL
    set -f
    for src in $srcs; do
        n=$((n + 1))
        # shellcheck disable=SC2086
        set -- $EXTRA_FLAGS
        IFS=$old_ifs
        cc_obj "$src" "$objdir/$n-$(basename "$src" .c).o" -fPIC -fvisibility=hidden "$@"
        IFS=$NL
    done
    set +f
    IFS=$old_ifs
    $CC $ARCH -shared -nostdlib "$S/usr/lib/crti.o" "$CRTBS" "$objdir"/*.o "-L$S/usr/lib" -lm \
        -lc "$LIBGCC" "$S/usr/lib/libc_nonshared.a" "$CRTES" "$S/usr/lib/crtn.o" \
        "-Wl,-rpath-link,$S/usr/lib" -o "$OUT/$name.so"
    write_launcher "$name" "$(cart_key_mode "$srcs")"
    echo "built $OUT/$name.so"
}

# cart_key_mode SRCS: --key-mode, else the first "gsg:key-mode N|keep" line in the
# sources, else 12. The game declares the controls it needs; its launcher applies them.
cart_key_mode() {
    if [ -n "$KEY_MODE" ]; then echo "$KEY_MODE"; return; fi
    old_ifs=$IFS
    IFS=$NL
    set -f
    for src in $1; do
        m=$(sed -n 's/.*gsg:key-mode[[:space:]]*\([0-9][0-9]*\|keep\).*/\1/p' "$src" | head -n 1)
        if [ -n "$m" ]; then IFS=$old_ifs; set +f; echo "$m"; return; fi
    done
    IFS=$old_ifs
    set +f
    echo 12
}

write_launcher() {
    name=$1 cart_mode=$2
    cat > "$OUT/run-$name.sh" <<RUN
#!/bin/sh
# Launch $name with gsgrun from this folder (custom firmware: /sdcard/bin/<folder>/).
cd "\$(dirname "\$0")" || exit 1
set -- "\$@" ./$name.so
# Firmware key mode this game needs (from its source or --key-mode at build time).
# The mode is global: it is set for this run only and the previous mode is restored.
cart_key_mode=$cart_mode
RUN
    cat >> "$OUT/run-$name.sh" <<'RUN'

# Mode 12 sends the keypad and the spinner (ABS_Z, wrapping); mode 25 sends the spinner as REL_X only.
# GSG_KEY_MODE overrides the cart's mode for one run (a number, or keep).
key_mode=/sys/devices/platform/usb_control/key_mode
mode=${GSG_KEY_MODE:-$cart_key_mode}
if [ "$mode" = keep ] || [ ! -w "$key_mode" ]; then
    exec ./gsgrun "$@"
fi
case "$mode" in
    *[!0-9]*) echo "GSG_KEY_MODE must be a number or keep" >&2; exit 2 ;;
esac
previous_mode=$(cat "$key_mode") || exit 1
runner=
cleanup() {
    status=$?
    trap - EXIT
    if [ -n "$runner" ]; then
        kill -TERM "$runner" 2>/dev/null || :
        wait "$runner" 2>/dev/null || :
    fi
    printf '%s\n' "$previous_mode" > "$key_mode" || status=1
    exit "$status"
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
printf '%s\n' "$mode" > "$key_mode" || exit 1
./gsgrun "$@" &
runner=$!
wait "$runner"
status=$?
runner=
exit "$status"
RUN
    chmod +x "$OUT/run-$name.sh"
}

if [ -n "$CART_NAME" ]; then
    srcs=
    for c in "$@"; do srcs="$srcs$NL$c"; done
    build_cart "$CART_NAME" "$srcs"
elif [ $# -gt 0 ]; then
    for c in "$@"; do build_cart "$(basename "$c" .c)" "$c"; done
else
    build_cart hello "$ROOT/examples/hello/hello.c"
    build_cart lumen "$ROOT/examples/lumen/lumen.c"
fi

[ -f "$OUT/gsg-leds.txt" ] || cp "$ROOT/tools/gsg-leds.txt" "$OUT/gsg-leds.txt"

# Report highest glibc symbol version each binary needs (firmware: 2.24).
for f in "$OUT"/gsgrun "$OUT"/*.so; do
    v=$(${CROSS}objdump -T "$f" | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -1)
    echo "  $(basename "$f") needs ${v:-no glibc}"
done
