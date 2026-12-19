#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
#
# Builds the decoder needed to mirror over Wi-Fi: downloads the pinned FFmpeg
# source from ffmpeg.org, checks it, applies the patch for the phone's changing
# resolution, and links tools/linux_wireless/decoder.c against it. Nothing
# outside the user's data and cache directories is changed.
set -eu

here=$(cd -- "$(dirname -- "$0")" && pwd)
root=$(cd -- "$here/../.." && pwd)
work=${XDG_CACHE_HOME:-$HOME/.cache}/iphonemirror/decoder-build
out=${XDG_DATA_HOME:-$HOME/.local/share}/iphonemirror/decoder
version=8.1.2
sha256=464beb5e7bf0c311e68b45ae2f04e9cc2af88851abb4082231742a74d97b524c

for tool in curl sha256sum tar patch python3 make gcc; do
    command -v "$tool" >/dev/null || { echo "$tool is required" >&2; exit 1; }
done
assembly=
if ! command -v nasm >/dev/null; then
    echo "warning: nasm is not installed. The decoder will use much more CPU." >&2
    echo "         Install nasm and run this script again." >&2
    assembly=--disable-x86asm
fi

mkdir -p "$work" "$out"
archive=$work/ffmpeg-$version.tar.xz
[ -f "$archive" ] || {
    curl -fL --proto '=https' -o "$archive.part" \
        "https://ffmpeg.org/releases/ffmpeg-$version.tar.xz"
    mv "$archive.part" "$archive"
}
echo "$sha256  $archive" | sha256sum -c --quiet

# Everything is rebuilt whenever the patch or these instructions change.
key=$(cat "$0" "$here/../patch_coredevice_ffmpeg.py" \
    "$root/third_party/rplayhub/ffmpeg-rvra.patch" | sha256sum | cut -d' ' -f1)
key="$key ${assembly:-asm}"
source=$work/ffmpeg-$version
build=$work/build
if [ ! -f "$build/.built" ] || [ "$(cat "$build/.built")" != "$key" ]; then
    rm -rf "$source" "$build"
    tar -xf "$archive" -C "$work"
    python3 "$here/../patch_coredevice_ffmpeg.py" "$source"
    mkdir -p "$build"
    (
        cd "$build"
        "$source/configure" --disable-everything --disable-autodetect \
            --disable-programs --disable-doc --disable-network \
            --disable-avdevice --disable-avformat --disable-avfilter \
            --disable-debug --disable-shared --enable-static --enable-pthreads \
            --enable-gpl --enable-version3 --enable-decoder=hevc,aac \
            --enable-swscale --enable-swresample $assembly >configure.log
        make -j"$(nproc)" >build.log 2>&1 || { tail -40 build.log >&2; exit 1; }
    )
    echo "$key" >"$build/.built"
fi

gcc -O2 -Wall -I"$source" -I"$build" "$root/tools/linux_wireless/decoder.c" \
    "$build/libavcodec/libavcodec.a" "$build/libswscale/libswscale.a" \
    "$build/libswresample/libswresample.a" "$build/libavutil/libavutil.a" \
    -lm -lpthread -o "$out/iphonemirror-wireless-decoder.new"
mv -f "$out/iphonemirror-wireless-decoder.new" "$out/iphonemirror-wireless-decoder"
cp "$root/third_party/rplayhub/LICENSE" "$out/LICENSE.rplayhub"
cp "$source/COPYING.GPLv3" "$out/LICENSE.FFmpeg"
echo "Wireless decoder ready: $out/iphonemirror-wireless-decoder"
