"""iostouch: injects precise touches into an iPhone directly over a USB tunnel.

How it works: since iOS 18 the Developer Disk Image (DDI) carries the ``dtuhidd``
daemon, which exposes ``com.apple.coredevice.hid.universalhidservice`` over
RemoteXPC. Sending 58-byte HID reports to its ``_ServiceID=257``
mainTouchscreen surface produces ``UIEventTypeTouches`` exactly equivalent to a
real finger.

Requirements: the device trusts this computer and has Developer Mode turned on.
The host needs no administrator rights (user-space tunnel), no jailbreak, and
no app installed on the phone.
"""

__all__ = []
