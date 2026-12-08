#!/bin/sh
# build-device.sh - cross-compile gsgrun and carts for GameStation Go (ARMv7 hard-float).
#
#   tools/build-device.sh [OUT_DIR] [cart.c ...]
#
# Default carts: examples/hello/hello.c and examples/lumen/lumen.c.
# Output: OUT_DIR/gsgrun, OUT_DIR/<cart>.so, OUT_DIR/run-<cart>.sh, OUT_DIR/gsg-leds.txt
#
# Needs: arm-linux-gnueabihf-gcc (Debian/Ubuntu: gcc-arm-linux-gnueabihf), curl.
# Fetches once into .gsg-cache/: glibc 2.23 sysroot (tools/make-sysroot.sh) and
# SDL 2.30.9 headers. Binaries link against firmware libSDL2-2.0.so.0 at run time
# and require only GLIBC_2.4..2.7 symbols, so they start on device firmware.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/build-device}
[ $# -gt 0 ] && shift
CARTS=${*:-"$ROOT/examples/hello/hello.c $ROOT/examples/lumen/lumen.c"}
CACHE=$ROOT/.gsg-cache
CC=${CROSS:-arm-linux-gnueabihf-}gcc
mkdir -p "$OUT" "$CACHE"

[ -d "$CACHE/sysroot" ] || "$ROOT/tools/make-sysroot.sh" "$CACHE/sysroot"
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
CFLAGS="$ARCH -O2 -std=gnu99 -Wall -Wextra -nostdinc -isystem $($CC -print-file-name=include) -isystem $S/usr/include -I$ROOT/include"
CRTBS=$($CC -print-file-name=crtbeginS.o)
CRTES=$($CC -print-file-name=crtendS.o)
LIBGCC=$($CC -print-libgcc-file-name)
LINK_TAIL="-L$S/usr/lib -lc $LIBGCC $S/usr/lib/libc_nonshared.a $CRTES $S/usr/lib/crtn.o -Wl,-rpath-link,$S/usr/lib"

# Stub libSDL2 so the linker records DT_NEEDED libSDL2-2.0.so.0; firmware provides the real one.
STUB=$CACHE/sdlstub
mkdir -p "$STUB"
$CC $CFLAGS -DSDL_MAIN_HANDLED -I"$CACHE/sdl2" -c "$ROOT/src/device/gsgrun.c" -o "$STUB/gsgrun.o"
${CROSS:-arm-linux-gnueabihf-}nm -u "$STUB/gsgrun.o" | awk '/ SDL_/{print "void " $2 "(void){}"}' > "$STUB/stub.c"
$CC $ARCH -shared -nostdlib -o "$STUB/libSDL2.so" -Wl,-soname,libSDL2-2.0.so.0 "$STUB/stub.c"

$CC $ARCH -pie -nostdlib "$S/usr/lib/Scrt1.o" "$S/usr/lib/crti.o" "$CRTBS" "$STUB/gsgrun.o" \
    -L"$STUB" -lSDL2 -L"$S/usr/lib" -ldl $LINK_TAIL \
    -Wl,--dynamic-linker=/lib/ld-linux-armhf.so.3 -o "$OUT/gsgrun"
echo "built $OUT/gsgrun"

for c in $CARTS; do
    name=$(basename "$c" .c)
    $CC $CFLAGS -fPIC -fvisibility=hidden -c "$c" -o "$STUB/$name.o"
    $CC $ARCH -shared -nostdlib "$S/usr/lib/crti.o" "$CRTBS" "$STUB/$name.o" -L"$S/usr/lib" -lm $LINK_TAIL \
        -o "$OUT/$name.so"
    cat > "$OUT/run-$name.sh" <<RUN
#!/bin/sh
# Launch $name with gsgrun from this folder (custom firmware: /sdcard/bin/<folder>/).
cd "\$(dirname "\$0")" && exec ./gsgrun "\$@" ./$name.so
RUN
    chmod +x "$OUT/run-$name.sh"
    echo "built $OUT/$name.so"
done
[ -f "$OUT/gsg-leds.txt" ] || cp "$ROOT/tools/gsg-leds.txt" "$OUT/gsg-leds.txt"

# Report highest glibc symbol version each binary needs (firmware: 2.24).
for f in "$OUT"/gsgrun "$OUT"/*.so; do
    v=$(${CROSS:-arm-linux-gnueabihf-}objdump -T "$f" | grep -oE 'GLIBC_[0-9.]+' | sort -Vu | tail -1)
    echo "  $(basename "$f") needs ${v:-no glibc}"
done
