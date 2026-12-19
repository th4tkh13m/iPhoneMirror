#!/usr/bin/env bash
# Builds a portable iPhone Mirror folder and tarball that carries its own Qt,
# FFmpeg and libplacebo, so it runs on distributions with other versions.
#
# Libraries that are tied to the host system stay out of the bundle: the C
# library, the C++ runtime, GPU drivers and their loaders, X11/Wayland,
# fonts, D-Bus, udev, PipeWire, ALSA and libusb.
#
# Usage: [VERSION=1.2.3] scripts/linux/make-portable.sh [output-dir]
#
# Set IPHONEMIRROR_DECODER to a decoder built by setup-wireless.sh to ship it,
# so Wi-Fi mirroring works without building it on the user's machine.
# Set IPHONEMIRROR_USBMUXD to the folder build-usbmuxd.sh made to ship that
# usbmuxd and setup-usbmuxd.sh, for distributions with usbmuxd 1.1.1.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${1:-$ROOT/build/portable}"
BUILD="$OUT/build"
NAME="iphonemirror-linux-$(uname -m)"
DIR="$OUT/$NAME"

command -v patchelf >/dev/null || { echo "patchelf is required" >&2; exit 1; }
QMAKE="$(command -v qmake6 || command -v qmake)"
QT_PLUGINS="$("$QMAKE" -query QT_INSTALL_PLUGINS)"
QT_QML="$("$QMAKE" -query QT_INSTALL_QML)"

cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr -DIPHONEMIRROR_BUILD_TESTS=OFF
cmake --build "$BUILD"
rm -rf "$DIR" "$OUT/stage"
DESTDIR="$OUT/stage" cmake --install "$BUILD"
mkdir -p "$DIR"
cp -r "$OUT/stage/usr/." "$DIR/"
rm -rf "$OUT/stage"

# Qt plugins and QML modules the app loads at run time.
mkdir -p "$DIR/plugins" "$DIR/qml"
for p in platforms xcbglintegrations imageformats platforminputcontexts iconengines \
         wayland-shell-integration wayland-graphics-integration-client wayland-decoration-client; do
    [ -d "$QT_PLUGINS/$p" ] && cp -r "$QT_PLUGINS/$p" "$DIR/plugins/"
done
rm -f "$DIR"/plugins/platforms/lib{qvnc,qlinuxfb,qeglfs,qminimalegl,qvkkhrdisplay}.so
cp -r "$QT_QML/QtQml" "$QT_QML/QtQuick" "$DIR/qml/"
cp "$QT_QML"/*.qmltypes "$DIR/qml/" 2>/dev/null || true
# Test-only and designer QML modules are not needed.
rm -rf "$DIR"/qml/QtQuick/{Controls/designer,LocalStorage,Particles,Scene2D,Scene3D,VirtualKeyboard,Pdf,Timeline,Dialogs} \
       "$DIR"/qml/QtQuick/Controls/{Imagine,Material,Universal,iOS,macOS,Windows}
find "$DIR/qml" -name '*designer*' -prune -exec rm -rf {} +

cat > "$DIR/bin/qt.conf" <<'EOF'
[Paths]
Prefix = ..
Plugins = plugins
QmlImports = qml
Qml2Imports = qml
EOF

# Libraries that must come from the host.
skip='^(ld-linux[^/]*|(libc|libm|libdl|libpthread|librt|libutil|libresolv|libnsl|libanl|libstdc\+\+|libgcc_s|libz|libcap|libxcb|libxcb-(dri2|dri3|glx|present|sync|xfixes|randr|shm|render|shape)|libpcre2-8|libffi|libexpat|libuuid|libblkid|libmount|libselinux|libudev|libsystemd|libusb-1\.0|libpipewire-0\.3|libasound|libpulse|libdbus-1|libvulkan|libgbm|libdrm|libfontconfig|libfreetype|libharfbuzz|libgpg-error|libgcrypt|libglib-2\.0|libgobject-2\.0|libgio-2\.0|libgmodule-2\.0|libgthread-2\.0)\.so|libGL|libEGL|libOpenGL|libva|libnvidia|libX|libxkbcommon|libwayland)'

copy_deps() {
    local f="$1" path base
    ldd "$f" 2>/dev/null | awk '/=> \//{print $3}' | while read -r path; do
        base="$(basename "$path")"
        [[ "$base" =~ $skip ]] && continue
        [ -e "$DIR/lib/$base" ] && continue
        cp -L "$path" "$DIR/lib/$base"
        echo "$path" >>"$OUT/bundled-libraries.txt"
        copy_deps "$DIR/lib/$base"
    done
}

mkdir -p "$DIR/lib"
: >"$OUT/bundled-libraries.txt"
for f in "$DIR/bin/iphonemirror" "$DIR"/lib/*.so* $(find "$DIR/plugins" "$DIR/qml" -name '*.so'); do
    copy_deps "$f"
done
# Second pass for libraries copied in the first one.
for f in "$DIR"/lib/*.so*; do copy_deps "$f"; done

# Point every binary at the bundled lib folder.
patchelf --set-rpath '$ORIGIN/../lib' "$DIR/bin/iphonemirror"
for f in "$DIR"/lib/*.so*; do patchelf --set-rpath '$ORIGIN' "$f"; done
while IFS= read -r f; do
    rel="$(realpath --relative-to="$(dirname "$f")" "$DIR/lib")"
    patchelf --set-rpath "\$ORIGIN/$rel" "$f"
done < <(find "$DIR/plugins" "$DIR/qml" -name '*.so')
strip --strip-unneeded "$DIR"/lib/*.so* 2>/dev/null || true

# The licenses of what was bundled, from the packages it came from.
if command -v dpkg >/dev/null; then
    notices="$DIR/share/doc/iphonemirror/third-party"
    mkdir -p "$notices"
    while read -r path; do
        dpkg -S "$(readlink -f "$path")" 2>/dev/null || dpkg -S "$path" 2>/dev/null || true
    done <"$OUT/bundled-libraries.txt" | cut -d: -f1 | sort -u | while read -r package; do
        if [ -f "/usr/share/doc/$package/copyright" ]; then
            cp "/usr/share/doc/$package/copyright" "$notices/$package.copyright"
        fi
    done
fi

if [ -n "${IPHONEMIRROR_DECODER:-}" ]; then
    mkdir -p "$DIR/libexec/iphonemirror"
    install -m 0755 "$IPHONEMIRROR_DECODER" "$DIR/libexec/iphonemirror/iphonemirror-wireless-decoder"
    for license in "$(dirname "$IPHONEMIRROR_DECODER")"/LICENSE.*; do
        [ -f "$license" ] && cp "$license" "$DIR/libexec/iphonemirror/"
    done
fi
if [ -n "${IPHONEMIRROR_USBMUXD:-}" ]; then
    mkdir -p "$DIR/libexec/iphonemirror"
    cp -r "$IPHONEMIRROR_USBMUXD" "$DIR/libexec/iphonemirror/usbmuxd"
    install -m 0755 "$ROOT/scripts/linux/setup-usbmuxd.sh" "$DIR/setup-usbmuxd.sh"
fi
install -m 0755 "$ROOT/scripts/linux/setup-control.sh" "$DIR/setup-control.sh"
install -m 0755 "$ROOT/scripts/linux/portable-install.sh" "$DIR/install.sh"
cp "$ROOT/LICENSE" "$DIR/" 2>/dev/null || true
cp "$ROOT/THIRD_PARTY_NOTICES.md" "$DIR/"

mkdir -p "$DIR/share/iphonemirror/udev"
cp "$ROOT/tools/linux/70-iphonemirror.rules" "$DIR/share/iphonemirror/udev/"
cp "$ROOT/docs/LINUX_APP.md" "$DIR/"
cat > "$DIR/iphonemirror" <<'EOF'
#!/bin/sh
HERE="$(dirname "$(readlink -f "$0")")"
exec "$HERE/bin/iphonemirror" "$@"
EOF
chmod +x "$DIR/iphonemirror"
cat > "$DIR/README.txt" <<'EOF'
iPhone Mirror for Linux (portable build)

This folder carries its own Qt, FFmpeg and libplacebo. The host still needs:
a Vulkan driver (Mesa or the vendor driver) and the Vulkan loader, X11 or
Wayland, fontconfig, PipeWire, libudev, libusb-1.0, and usbmuxd for USB.

Run it in place:
  ./iphonemirror

Or install it (adds a menu entry and the iphonemirror command):
  ./install.sh                 for this user, in ~/.local
  sudo ./install.sh --system   for everyone, in /opt (also installs the udev rule)
  ./install.sh --uninstall     removes it again (add --system for /opt)

For a USB device, install the udev rule once (install.sh --system does this):
  sudo install -m 0644 share/iphonemirror/udev/70-iphonemirror.rules /etc/udev/rules.d/
  sudo udevadm control --reload-rules

Touch control and Wi-Fi mirroring need a Python helper environment. Install uv
(https://docs.astral.sh/uv/), then run, as your user:
  ./setup-control.sh
The Wi-Fi decoder is included when this build ships libexec/iphonemirror.

Wired capture needs a usbmuxd that supports the capture configuration.
usbmuxd 1.1.1, which most distributions ship (Ubuntu included), does not: the
app then stays on "Connecting…". Switch to the usbmuxd included here once with:
  sudo ./setup-usbmuxd.sh
then unplug and replug the iPhone. sudo ./setup-usbmuxd.sh --uninstall undoes it.
Log: ~/.local/state/iPhoneMirror/core.log
EOF

archive="$NAME"
if [ -n "${VERSION:-}" ]; then
    echo "$VERSION" > "$DIR/VERSION"
    archive="iphonemirror-$VERSION-linux-$(uname -m)"
fi
tar -C "$OUT" -czf "$OUT/$archive.tar.gz" "$NAME"
(cd "$OUT" && sha256sum "$archive.tar.gz" > "$archive.tar.gz.sha256")
echo "$OUT/$archive.tar.gz"
