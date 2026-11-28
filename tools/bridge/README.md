<!-- SPDX-License-Identifier: GPL-3.0-only -->

# Touch bridge

Copied unmodified from https://github.com/RayrenSX/iPhoneMirror at commit
`6ad1317` (`tools/`, GPL-3.0-only). `requirements.txt` is its packaging recipe's
list without the packaging tool.

`iostouch/qt` is left out on purpose. It claims the usbmux USB interface itself,
which the Windows build needs while mirroring; on Linux `usbmuxd` keeps serving
the device, so the bridge uses it and reports `capture_mux_unavailable`.

Protocol: see the upstream document `docs/USB_TOUCH_BRIDGE_USAGE.md`.
