#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
#
# Installs a portable iPhone Mirror build. Shipped as install.sh at the top of
# the portable folder and run by the self-extracting installer.
#
#   ./install.sh             install for this user (~/.local)
#   sudo ./install.sh --system   install for everyone (/opt, /usr/local)
#   ./install.sh --uninstall     remove a user install (add --system for /opt)
set -eu

here=$(cd -- "$(dirname -- "$0")" && pwd)
mode=user
action=install
for arg in "$@"; do
    case $arg in
        --system) mode=system ;;
        --user) mode=user ;;
        --uninstall) action=uninstall ;;
        -h|--help) sed -n '4,10p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "unknown option: $arg" >&2; exit 2 ;;
    esac
done

if [ "$mode" = system ]; then
    [ "$(id -u)" = 0 ] || { echo "--system needs root: run it with sudo" >&2; exit 1; }
    prefix=/opt/iphonemirror
    bindir=/usr/local/bin
    appdir=/usr/local/share/applications
    udevdir=/etc/udev/rules.d
else
    [ "$(id -u)" != 0 ] || { echo "Run without sudo for a user install, or pass --system" >&2; exit 1; }
    data=${XDG_DATA_HOME:-$HOME/.local/share}
    prefix=$HOME/.local/opt/iphonemirror
    bindir=$HOME/.local/bin
    appdir=$data/applications
    udevdir=
fi

refresh_menu() {
    command -v update-desktop-database >/dev/null &&
        update-desktop-database "$appdir" >/dev/null 2>&1 || true
}

if [ "$action" = uninstall ]; then
    rm -rf "$prefix"
    rm -f "$bindir/iphonemirror" "$appdir/iphonemirror.desktop"
    [ -n "$udevdir" ] && rm -f "$udevdir/70-iphonemirror.rules"
    refresh_menu
    echo "iPhone Mirror removed from $prefix"
    exit 0
fi

[ -x "$here/bin/iphonemirror" ] || { echo "Run this from the unpacked iPhone Mirror folder" >&2; exit 1; }

if [ "$here" != "$prefix" ]; then
    rm -rf "$prefix.new"
    mkdir -p "$(dirname "$prefix")"
    cp -a "$here" "$prefix.new"
    rm -rf "$prefix"
    mv "$prefix.new" "$prefix"
fi

mkdir -p "$bindir" "$appdir"
ln -sf "$prefix/iphonemirror" "$bindir/iphonemirror"
sed -e "s|^Exec=.*|Exec=$prefix/iphonemirror|" \
    -e "s|^Icon=.*|Icon=$prefix/share/pixmaps/iphonemirror.png|" \
    "$prefix/share/applications/iphonemirror.desktop" >"$appdir/iphonemirror.desktop"
refresh_menu

rule=$prefix/share/iphonemirror/udev/70-iphonemirror.rules
if [ -n "$udevdir" ]; then
    install -m 0644 "$rule" "$udevdir/"
    udevadm control --reload-rules 2>/dev/null || true
    udevadm trigger --subsystem-match=usb 2>/dev/null || true
fi

echo "iPhone Mirror installed in $prefix"
echo "Start it from your app menu or with: iphonemirror"
case ":$PATH:" in *":$bindir:"*) ;; *) echo "($bindir is not on your PATH)";; esac

if [ -x "$prefix/setup-usbmuxd.sh" ]; then
    if [ "$mode" = system ]; then
        "$prefix/setup-usbmuxd.sh"
    else
        echo
        echo "For USB mirroring, run this once. It installs the udev rule and the"
        echo "usbmuxd that supports screen capture (Ubuntu's 1.1.1 does not):"
        echo "  sudo $prefix/setup-usbmuxd.sh"
    fi
elif [ -z "$udevdir" ]; then
    echo
    echo "To let the app open the iPhone over USB, install the udev rule once:"
    echo "  sudo install -m 0644 $rule /etc/udev/rules.d/"
    echo "  sudo udevadm control --reload-rules"
fi

echo
if [ "$mode" = user ] && command -v uv >/dev/null; then
    echo "Setting up touch control and Wi-Fi mirroring..."
    "$prefix/setup-control.sh" || echo "Control setup failed; run $prefix/setup-control.sh again later."
else
    echo "For touch control and Wi-Fi mirroring, install uv and run, as your user:"
    echo "  $prefix/setup-control.sh"
fi
