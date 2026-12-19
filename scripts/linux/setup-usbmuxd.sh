#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
#
# Switches the system's usbmuxd service to the usbmuxd shipped with this build,
# which supports the capture configuration that wired mirroring needs. usbmuxd
# 1.1.1, which most distributions ship, does not: the phone is forced back out
# of capture mode and the app stays on "Connecting…".
#
# Nothing from the distribution is replaced or removed. The daemon goes to
# /usr/local/lib/iphonemirror, and a systemd drop-in plus a udev rule in /etc
# point the existing usbmuxd service at it. Other iPhone tools keep working:
# this is a newer usbmuxd, not a different one.
#
#   sudo ./setup-usbmuxd.sh              switch to the bundled usbmuxd
#   sudo ./setup-usbmuxd.sh --uninstall  go back to the distribution's
set -eu

here=$(cd -- "$(dirname -- "$0")" && pwd)
bundled=$here/libexec/iphonemirror/usbmuxd
target_dir=/usr/local/lib/iphonemirror
target=$target_dir/usbmuxd
dropin_dir=/etc/systemd/system/usbmuxd.service.d
dropin=$dropin_dir/iphonemirror.conf
rule=/etc/udev/rules.d/39-usbmuxd.rules
access_rule=/etc/udev/rules.d/70-iphonemirror.rules
marker="# Installed by iPhone Mirror setup-usbmuxd.sh"

[ "$(id -u)" = 0 ] || { echo "Run it with sudo: sudo $0 $*" >&2; exit 1; }

reload() {
    systemctl daemon-reload
    udevadm control --reload-rules || true
    # A running daemon is replaced now; otherwise udev starts the right one
    # when the phone is plugged in.
    if systemctl is-active --quiet usbmuxd; then systemctl restart usbmuxd; fi
    udevadm trigger --subsystem-match=usb --attr-match=idVendor=05ac || true
}

if [ "${1:-}" = --uninstall ]; then
    rm -f "$dropin" "$target"
    rmdir "$dropin_dir" "$target_dir" 2>/dev/null || true
    if [ -f "$rule" ] && grep -q "$marker" "$rule"; then rm -f "$rule"; fi
    reload
    echo "usbmuxd is back to the distribution's version."
    exit 0
fi

[ -x "$bundled/usbmuxd" ] || { echo "This build does not include usbmuxd ($bundled)" >&2; exit 1; }
if ! id usbmux >/dev/null 2>&1; then
    echo "The usbmux system user is missing. Install your distribution's usbmuxd" >&2
    echo "package first (for example: sudo apt install usbmuxd), then run this again." >&2
    exit 1
fi
command -v systemctl >/dev/null || { echo "This setup needs systemd." >&2; exit 1; }

mkdir -p "$target_dir" "$dropin_dir" "$(dirname "$rule")"
install -m 0755 "$bundled/usbmuxd" "$target.new"
mv -f "$target.new" "$target"
cat > "$dropin" <<EOF
$marker
[Service]
ExecStart=
ExecStart=$target --user usbmux --systemd
EOF
{
    echo "$marker"
    echo "# Overrides the distribution's rule of the same name; remove with"
    echo "# setup-usbmuxd.sh --uninstall."
    sed "s|@sbindir@/usbmuxd|$target|g" "$bundled/39-usbmuxd.rules.in"
} > "$rule"
if [ -f "$here/share/iphonemirror/udev/70-iphonemirror.rules" ]; then
    install -m 0644 "$here/share/iphonemirror/udev/70-iphonemirror.rules" "$access_rule"
fi
reload

echo "usbmuxd now runs $("$target" --version)."
echo "Unplug the iPhone and plug it in again, then start iPhone Mirror."
