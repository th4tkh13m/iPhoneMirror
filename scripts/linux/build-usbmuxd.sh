#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
#
# Builds a usbmuxd that supports the capture configuration ("Valeria"), which
# wired capture needs. usbmuxd 1.1.1, the release most distributions ship,
# forces the device back out of it (see docs/LINUX_PORT.md). The libplist,
# libimobiledevice-glue, libusbmuxd, libtatsu and libimobiledevice it needs are
# built from pinned commits and linked in statically, so the result depends
# only on libusb, OpenSSL, libudev and libcap from the host.
#
# Usage: scripts/linux/build-usbmuxd.sh <output-dir>
# Needs git, autoconf, automake, libtool, pkg-config, make, a C compiler and
# the development files of libusb-1.0, OpenSSL, libudev and libcurl.
set -euo pipefail

OUT="$(mkdir -p "${1:?output directory}" && cd "$1" && pwd)"
WORK="${IPHONEMIRROR_USBMUXD_WORK:-${XDG_CACHE_HOME:-$HOME/.cache}/iphonemirror/usbmuxd-build}"
PREFIX="$WORK/prefix"

# Each repository at the commit this build was verified with.
REPOS=(
    "libplist 5f87f0618b7f05508f990c366d6b4bb4ef3349c5"
    "libimobiledevice-glue 864943c7ad090ca1d90f49d1cd1321a84e9db617"
    "libusbmuxd 9e277ffea2f43d95e1c39af5a181958547b88592"
    "libtatsu 5d31f587710e30a1de07f47e6b5e47badef6b450"
    "libimobiledevice 844a88b8acaf531c6b80f8163b7a2f7ebb76b200"
    "usbmuxd 78a75a31a6c016782a7aeb82cc14b331a7adbc83"
)

mkdir -p "$WORK"
rm -rf "$PREFIX"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig"
: > "$OUT/SOURCES.txt"
for entry in "${REPOS[@]}"; do
    read -r name commit <<<"$entry"
    src="$WORK/$name"
    if [ ! -d "$src/.git" ]; then
        git clone --quiet "https://github.com/libimobiledevice/$name.git" "$src"
    fi
    git -C "$src" fetch --quiet origin "$commit" 2>/dev/null || true
    git -C "$src" checkout --quiet --force "$commit"
    git -C "$src" clean --quiet -fdx
    echo "https://github.com/libimobiledevice/$name $commit" >> "$OUT/SOURCES.txt"
    echo "Building $name"
    (
        cd "$src"
        if [ "$name" = usbmuxd ]; then
            ./autogen.sh --prefix=/usr/local --runstatedir=/run \
                --with-udevrulesdir="$PREFIX/udev" \
                --with-systemdsystemunitdir="$PREFIX/systemd" >build.log 2>&1
        else
            ./autogen.sh --prefix="$PREFIX" --disable-shared --enable-static \
                --with-pic --without-cython >build.log 2>&1
        fi
        make -j"$(nproc)" >>build.log 2>&1 || { tail -40 build.log >&2; exit 1; }
        [ "$name" = usbmuxd ] || make install >>build.log 2>&1
    )
done

src="$WORK/usbmuxd"
grep -q has_valeria "$src/src/usb.c" || { echo "this usbmuxd lacks Valeria support" >&2; exit 1; }
install -m 0755 "$src/src/usbmuxd" "$OUT/usbmuxd"
strip "$OUT/usbmuxd"
# The udev rule with the daemon's path left for the installer to fill in.
grep -v '^#' "$src/udev/39-usbmuxd.rules.in" | grep -v '^$' |
    sed 's|@udev_activation_rule@|ENV{SYSTEMD_WANTS}="usbmuxd.service"|' \
    > "$OUT/39-usbmuxd.rules.in"
cp "$src/COPYING.GPLv2" "$OUT/LICENSE.usbmuxd.GPLv2"
cp "$src/COPYING.GPLv3" "$OUT/LICENSE.usbmuxd.GPLv3"
cp "$WORK/libplist/COPYING.LESSER" "$OUT/LICENSE.libplist"
cp "$WORK/libimobiledevice/COPYING.LESSER" "$OUT/LICENSE.libimobiledevice"
cp "$WORK/libimobiledevice-glue/COPYING" "$OUT/LICENSE.libimobiledevice-glue"
cp "$WORK/libusbmuxd/COPYING" "$OUT/LICENSE.libusbmuxd"
cp "$WORK/libtatsu/COPYING" "$OUT/LICENSE.libtatsu"
"$OUT/usbmuxd" --version
