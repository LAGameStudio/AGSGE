#!/bin/sh
# make-sysroot.sh DIR - build a glibc 2.23 / Linux 4.4 ARMHF sysroot for
# GameStation Go binaries. Device firmware uses an older glibc than modern
# distros (community ports target Debian Stretch, glibc 2.24; kernel 4.4.194),
# so linking against the host cross glibc produces binaries that refuse to
# start on device ("GLIBC_2.34 not found"). Ubuntu 16.04's cross packages
# (glibc 2.23, kernel headers 4.4) are older than firmware, which is what we
# want: anything linked against them runs there.
#
# Needs: curl, sha256sum, ar (or arm-linux-gnueabihf-ar), tar, xz/gzip. Downloads ~6 MB from archive.ubuntu.com.
set -eu
DEST=${1:-sysroot-gsg}
BASE=http://archive.ubuntu.com/ubuntu/pool/main/c/cross-toolchain-base
AR=${AR:-$(command -v ar || command -v arm-linux-gnueabihf-ar || echo ar)}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

fetch() { # file sha256
    echo "fetch $1"
    curl -fsSL -o "$TMP/$1" "$BASE/$1"
    echo "$2  $TMP/$1" | sha256sum -c - >/dev/null
    mkdir -p "$TMP/x"
    (cd "$TMP/x" && "$AR" x "../$1" && tar -xf data.tar.* && rm -f data.tar.* control.tar.* debian-binary)
}
fetch libc6-armhf-cross_2.23-0ubuntu3cross1_all.deb 2f5d378181bc28257cfec3754e32710cbfe084927e8b384bbdcaf3cc61ffc4e4
fetch libc6-dev-armhf-cross_2.23-0ubuntu3cross1_all.deb df0d383627fd547f6e5ecf0cb5de01436c81d5f5f58af7a912c55d446e475eaf
fetch linux-libc-dev-armhf-cross_4.4.0-18.34cross1_all.deb ecf05d02895ca69d4fb1cc92c89f9e4587c58764a4bbc9d56f09771313b7c924

mkdir -p "$DEST/usr"
cp -a "$TMP/x/usr/arm-linux-gnueabihf/include" "$DEST/usr/include"
cp -a "$TMP/x/usr/arm-linux-gnueabihf/lib" "$DEST/usr/lib"
# Linker scripts name absolute /usr/arm-linux-gnueabihf/lib paths; make them sysroot-relative.
for f in "$DEST/usr/lib/libc.so" "$DEST/usr/lib/libpthread.so" "$DEST/usr/lib/libm.so"; do
    [ -f "$f" ] && sed -i 's#/usr/arm-linux-gnueabihf/lib/##g' "$f"
done
ln -sfn usr/lib "$DEST/lib"
echo "sysroot ready: $DEST (glibc 2.23, linux headers 4.4)"
