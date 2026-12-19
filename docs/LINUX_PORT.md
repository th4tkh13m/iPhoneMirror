<!-- SPDX-License-Identifier: GPL-3.0-only -->

# Linux port (fork modification notes)

This file is this fork's **statement of modifications and status record**
relative to upstream iPhoneMirror. It meets the GNU GPL v3.0 §5(a) requirement
to mark a modified version, and it is the single source of truth for the
port's progress.

> [!NOTE]
> **Current state (2026-12).** The port is usable. The Qt app in `src/LinuxApp`
> mirrors over USB and Wi-Fi and controls the device through the developer
> services or as a Bluetooth keyboard and mouse. CI publishes a portable build
> for every push to `linux-port`. For building, installing and using it, see
> [LINUX_APP.md](LINUX_APP.md). The sections below are the engineering log in
> the order the work happened. Plans in them (an Avalonia GUI, UxPlay, the
> `src/LinuxShell` prototype) were superseded by the Qt app, as the
> [final sections](#qt-app-and-later-work) record.

## Fork information

| Item | Value |
|---|---|
| Upstream project | <https://github.com/RayrenSX/iPhoneMirror> |
| Upstream license | GNU GPL v3.0 only (unchanged) |
| Fork base commit | `3090cafd2edf46834123193473cc3a70561e4aec` |
| Fork base version | upstream v1.8.1 (2026-08-30) |
| Fork changes began | 2026-09-04, ongoing |
| License of code added in this fork | GPL-3.0-only (same as upstream) |

The upstream author is not affiliated with this fork. Do not file this fork's
issues in the upstream repository.

## Port goals and architecture decisions

The scope is to replace the Windows-specific subsystems with native Linux
equivalents, **without changing the behavior of the protocol and policy layers**.
The technical route decided at the start:

| Subsystem | Upstream (Windows) | This fork (Linux) |
|---|---|---|
| Repository strategy | — | One cross-platform tree; the Windows build keeps compiling |
| GUI | WPF / .NET 10 | Avalonia (X11 backend + Vulkan rendering), reusing the existing Services/ViewModels/localization |
| Rendering | D3D11 + DirectComposition | libplacebo (Vulkan backend) + Avalonia `CompositionDrawingSurface` |
| Audio | WASAPI | Native PipeWire |
| Video decoding | Media Foundation | FFmpeg (VAAPI / software) |
| USB capture | libusb-win32 kernel filter driver + libusb-1.0 | libusb-1.0 + our own usbmux client (AF_UNIX) |
| Device discovery | SetupAPI / cfgmgr32 | libudev / sysfs |
| Driver installation | `iPhoneMirror.Driver.exe` | Not needed; a udev rule and documentation instead |
| AirPlay engine | vendored `airplay2dll.dll` (AirPlayServer v1.1.2) | UxPlay `lib/` (GPL-3.0, built from source) |
| DNS-SD | our own `DnsSdShim.cpp` | Avahi's `libdns_sd` compatibility layer |
| Virtual camera | Media Foundation | Deferred (v4l2loopback / PipeWire) |

(The GUI ended up as a Qt Quick app rather than Avalonia, and wireless mirroring
uses the device's developer connection rather than UxPlay; see the final
sections.)

The hard rule of the shared tree: **existing upstream files may only have
interfaces extracted from them, never smuggled behavior changes.** Linux
backends are always new files.

## Status

Legend: `[ ]` not started · `[~]` in progress · `[x]` done · `[!]` blocked

| Phase | Content | Status |
|---|---|---|
| P0 | Fork statement, license compliance, SPDX baseline | `[x]` |
| P1 | Cross-platform CMake; portable modules build and pass tests on Linux | `[x]` |
| P1-WP1 | Purely mechanical extraction: `VideoFormats.h`/`VideoFrameCopy.cpp`, `PcmBufferPolicy.{h,cpp}`, `Text/Utf`, cross-platform `Socket` + AF_UNIX, trimmed `QtUsbTransport` | `[x]` |
| P1-S1 | Spike: read-only libusb enumeration + reading the hidden configuration descriptor | `[x]` |
| P1-S2 | Spike: AF_UNIX usbmux `ListDevices` | `[x]` |
| P1-S3 | Spike: native surface embedded in Avalonia | `[x]` |
| P1-S4 | Spike: decode → dmabuf → libplacebo on screen, with latency measured | `[x]` |
| P2 | Seams in `CaptureSession.cpp` so it is shared (option X; `wchar_t` kept, `ApiVersion` stays 18) | `[x]` |
| P3-WP3 | `LinuxCoreApi.cpp` + `LinuxDeviceManager` + `LinuxEnvironmentProbe` + udev rule | `[x]` |
| P3-WP4 | Re-enumeration recovery policy + libudev monitor + headless capture tool (USB half passed on a real device) | `[x]` |
| P3 | Linux USB capture produces a picture (**passed**: 849 video frames + 1164 audio packets written from a real device) | `[x]` |
| P5-WP6d | `im_start_capture` wired to the shared `CaptureSession`; the real device's picture in the Avalonia window | `[x]` |
| P4 | FFmpeg decoding / libplacebo rendering / PipeWire audio | `[x]` |
| P4-WP5A | `LinuxFFmpegVideoDecoder`: libavcodec decoding + libswscale conversion to NV12/P010 | `[x]` |
| P4-WP5B | `LinuxPipeWireAudioRenderer`: PipeWire playback, queue policy shared with WASAPI | `[x]` |
| P4-WP5C | VAAPI hardware decoding, always falling back to software on failure; bit-identical to software | `[x]` |
| P4-WP5D1 | `LinuxPlaceboRenderer`: NV12/P010 → libplacebo → RGBA, matching the CPU color math | `[x]` |
| P4-WP5D2 | Exported memory FD + two-way Vulkan semaphores (the Avalonia import side belongs to WP6) | `[x]` |
| P5-WP6a | Preview C ABI (`LinuxPreviewApi.h`, 5 exports, self-checking ABI sizes) | `[x]` |
| P5-WP6b | Minimal Avalonia shell: import + on screen + animation all pass (shows a file, no device) | `[x]` |
| P5 | GUI (done as the Qt app in `src/LinuxApp` instead of a full Avalonia port) | `[x]` |
| P6 | Wireless mirroring (done over the device's developer connection instead of UxPlay) | `[x]` |
| P7 | Packaging, CI, documentation (portable build, release workflow, LINUX_APP.md) | `[x]` |

CI status (2026-09-05): `linux-build.yml` (GCC/Clang matrix) and
`windows-build.yml` both pass on the fork. `windows-2025-vs2026` is a
GitHub-hosted image label (VS 2026 + CMake 4.4.2), not a self-hosted machine.

WP1 extraction (zero behavior change, rechecked by Windows CI): the
platform-neutral parts of `MediaFoundationDecoder` (enums, `DecodedFrame`,
buffering/letterbox/color math) were split into `Media/VideoFormats.h` +
`Media/VideoFrameCopy.cpp`; `materialize_gpu_frame` (D3D11) and
`classify_dxva_mode` (DXVA constants) stay in the Windows translation unit. The
WASAPI ring buffer and queue threshold policy were split into
`Audio/PcmBufferPolicy.{h,cpp}` (PipeWire reuses it). New `Text/Utf` (WinAPI on
Windows, hand-written UTF-8↔UTF-32 on Linux, with the `UtfTests` unit test).
`Transport/Socket` became cross-platform and gained `connect_unix` (for the
AF_UNIX usbmuxd socket); `QtUsbTransport`'s UsbDk probe is wrapped in `#ifdef`,
and Linux uses the system libusb-1.0.

P2 shares `CaptureSession.cpp` (option X: the 2402-line handshake state machine,
watchdog, protected-content detection, decoder switching and video queue budget
are now one copy used by both platforms):

- Media backends go through the seams `Media/IVideoDecoder.h` and
  `Audio/IAudioRenderer.h`, constructed per platform by the factory in
  `Media/ActiveVideoDecoder.h`. Windows uses Media Foundation and WASAPI; Linux
  now uses `Media/LinuxFFmpegVideoDecoder.cpp` and
  `Audio/LinuxPipeWireAudioRenderer.cpp`, with the platform choice kept in
  `Media/LinuxMediaBackends.cpp` (before WP5 it was called
  `LinuxMediaStubs.cpp` and held stubs that threw "not implemented yet").
- The libusb0/UsbDk backend, `LibUsb0RestoreLease`,
  `restore_libusb0_configuration` and PnP observation are all inside
  `#ifdef _WIN32`. The `UsbBackend` enum keeps its three values, so backend
  affinity bookkeeping and diagnostics remain one piece of code; Linux only
  ever picks `LibUsb1`.
- usbmux endpoint access is abstracted as `for_each_usbmux_endpoint`: Windows
  probes loopback 27015/37015, Linux connects to `/var/run/usbmuxd`.
- `Logging` became cross-platform: `getrandom`/`getpid`/`getenv`/`localtime_r`,
  and SHA-256 moved from BCrypt to libcrypto (**used only to anonymize device
  serials in the log**; the salt is random per process).
- `apple_usb_serial_equal` and serial normalization were extracted from the
  libusb0 backend into `Transport/AppleUsbSerial.{h,cpp}`.
- On Linux, Apple USB device state queries are answered by
  `Device/LinuxAppleUsbDiscovery.cpp`: filter driver safety is a **genuine
  Safe** (there is no filter driver on the Linux path at all), and
  `is_apple_usb_parent_present` uses libusb enumeration. The remaining PnP
  interface state queries have no Linux counterpart and are only called from
  Windows branches.

New Linux system dependencies: `libusb-1.0`, `libcrypto` (resolved through
`pkg-config`; CI installs `libusb-1.0-0-dev libssl-dev pkg-config`).

WP3, the Linux C ABI and environment probing:

- `src/LinuxCoreApi.cpp` implements all 60 exports of `CoreApi.h`. **Real
  implementations** at that point: `im_initialize`/`im_shutdown`/
  `im_api_version`/`im_log_message`/`im_last_error`/`im_get_environment`/
  `im_refresh_devices(_ex)`. The other exports returned an explicit failure
  naming the responsible WP in the error string; **no export ever returns Ok
  without having done its work**, or a caller would hold an Ok and wait for
  frames forever.
- `Device/LinuxEnvironmentProbe.{h,cpp}` answers the two Linux-specific
  questions: usbmuxd state and permission on the Apple USB device node.
  usbmuxd has four states: **not installed**; **installed but not running**
  (udev starts it when a device is plugged in, so with no device this is
  normal, not a fault); **socket present but refusing connections**; and
  **connected**. Device node permission is judged by attempting a libusb open;
  `LIBUSB_ERROR_ACCESS` is exactly the failure that has to be told apart.
- `Device/LinuxDeviceManager.cpp` fills `EnvironmentRecord`/`DeviceRecord`:
  `apple_mobile_device_service_*` maps to usbmuxd, `capture_usbmux` is always
  false (Linux has only one usbmuxd), and `usbdk_backend` reports "known and
  unavailable". Device enumeration merges two sources, AF_UNIX usbmux and
  libusb: a device can be visible on USB but not claimed by usbmuxd, which is
  exactly the state the hidden capture configuration leaves behind.
- `tools/linux/70-iphonemirror.rules`: relies on `TAG+="uaccess"` so systemd
  adds an ACL for the user of the active local session. It **does not change
  OWNER, does not touch `bConfigurationValue`, and does not start or stop
  services**, and needs neither `usermod` nor a new login. Its number comes
  after usbmuxd's 39-. Headless/SSH sessions have no active seat, so `uaccess`
  does not cover them; a comment shows how to use a group instead.
- The acceptance tool `iPhoneMirror.Linux.EnvironmentReport` (read-only, needs
  no device):

```sh
LD_LIBRARY_PATH=build/linux/src/Core \
  ./build/linux/src/Core/iPhoneMirror.Linux.EnvironmentReport
```

Measured on this machine (2026-09-05, no device attached): before the udev rule
was installed, the diagnosis ended with "wired capture is not available yet";
after `install` + `udevadm control --reload-rules` that conclusion went away,
and `im_start_capture` steadily returned `-7`, stating that WP4/WP5 were
responsible. Whether the `uaccess` ACL really lands on the `/dev/bus/usb` node
was **not verified** until WP4's real-device gate.

### WP4: re-enumeration recovery (**verified on a real device**)

This is the countermeasure for the highest-risk constraint in §4.1. Windows does
not need it: AppleUsbFilter keeps the configuration selected by 0x52.

**A factual correction to the handover document.** The handover document said
"usbmuxd's `39-usbmuxd.rules` contains `ACTION=="add",
ATTR{bConfigurationValue}="0"`, so udev writes the active configuration back to
0". Measurement shows **that is not what happens**: when we lose the
configuration, the value written is **4** (the device's normal highest
configuration), and with usbmuxd stopped, configuration 5 stays indefinitely.
**The real competitor is the usbmuxd daemon itself, not that udev rule.** So the
countermeasure is not "race udev" but "finish the claim before usbmuxd claims";
see the 14 ms timing below.

- `Capture/UsbReenumerationPolicy.h`: a pure state machine that caps resends at
  5 and **counts how often the configuration was overwritten**.
  `StableSamplesBeforeClaim = 1`. **This was changed too**: originally two
  consecutive samples had to show the QuickTime configuration before claiming,
  but measurement showed that one wait is enough to lose the race, so the claim
  must happen as soon as the configuration is seen once. The unit test
  `UsbReenumerationPolicyTests` covers classification priority, overwrite
  counting, and not falsely reporting success once the budget is exhausted.
- `Device/LinuxUdevMonitor.{h,cpp}`: a libudev netlink listener. Polling libusb
  can only answer "is the device there", not "did it just reappear", and the
  latter is the edge we need to catch. `bConfigurationValue` is read from sysfs
  **without opening the device**, so it can be read even in the window before
  udev has granted access to the node. The last component of the devpath (the
  port chain) serves as an identity that is stable across re-enumeration;
  address and product id both change.
- `Transport/LinuxUsbConfiguration.{h,cpp}`: Linux-only SET_CONFIGURATION and
  `ClaimedQuickTimeInterface`. `LIBUSB_ERROR_BUSY` means usbmuxd still holds the
  interface: an expected race, not a fault.
- `tools/LinuxHeadlessCapture.cpp` (built only with
  `-DIPHONEMIRROR_BUILD_DANGEROUS_USB_TOOLS=ON`): runs the whole chain and writes
  the raw streams to disk, **with no decoding, no rendering and no window**. That
  way the USB half can be verified on its own without waiting for the FFmpeg
  decoder, and a file any player can open is harder evidence than a preview
  window. Video is written as Annex-B (with parameter sets, which a raw dump
  would otherwise lose) and audio as RIFF/WAVE. Every exit path sends the
  HPA0/HPD0 stop control and requests the normal configuration back.

```sh
cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DIPHONEMIRROR_BUILD_DANGEROUS_USB_TOOLS=ON
cmake --build build/linux
./build/linux/src/Core/iPhoneMirror.Linux.HeadlessCapture \
    --serial <udid> --seconds 15 --verbose
```

**Verified** (see the real-device sections below): the `uaccess` ACL really
lands on the `/dev/bus/usb` node; `0x52 wIndex=2` really re-enumerates and adds
the capture configuration; resending SET_CONFIGURATION plus an atomic claim
holds the configuration; usbmuxd really does grab the device, and gives up
completely if it cannot; and the handshake state machine gets past
`WaitingForPing` on iOS 27 Beta 4.

**Not yet verified** at that point: why bulk OUT writes always time out.

### WP4 real-device measurements (2026-09-05, iPad Air M3 / iPadOS 27 Beta 4)

Device: `05ac:12ab`, udid `00008122-000161993C98401C`, port `3-2`.

**Verified**:

| Item | Result |
|---|---|
| `uaccess` ACL | **Works**. `/dev/bus/usb/003/032` is owned by `usbmux:root`, but its ACL contains `user:furruka:rw-`, which is exactly what `TAG+="uaccess"` produces |
| usbmuxd started by udev | **True**. After plugging in, `usbmuxd.service` went from inactive to running by itself |
| S1 on a real device (libusb enumeration) | **Passed**, `apple usb devices: 1` |
| S2 on a real device (AF_UNIX usbmux ListDevices) | **Passed**; the project's own `Plist.cpp` decoded the udid |
| 0x52 `wIndex=2` | **Works**. After the device re-enumerated, `bNumConfigurations` went from 4 to 5; the new configuration 5 = `PTP + Apple Mobile Device + Valeria` |
| `expected_quicktime_configuration = highest + 1` | **Guessed right**: it is 5 |
| QuickTime endpoints | Descriptors and endpoints obtained: config=5 interface=2 alt=0 in=0x84 out=0x03, 512 bytes |

**Root cause correction: what stands in the way is usbmuxd, not udev.**

The original assumption in §4.1 said udev writes `bConfigurationValue` back to
**0**. The rule text does contain `ATTR{bConfigurationValue}="0"`, and
`PRODUCT=5ac/12ab/1503` does match `5ac/12[9a][0-9a-f]/*`. But the measured value
when the configuration was lost is **4**, not 0:

```
14:11:16.462  cfg=5     ← our SET_CONFIGURATION succeeded (log applied=true)
14:11:16.488  ← +26 ms, every later set is LIBUSB_ERROR_BUSY (someone claimed the interface)
14:11:16.703  cfg=4     ← +240 ms, the configuration is switched back to 4
```

The decisive experiment: after `systemctl stop usbmuxd`, writing
`bConfigurationValue=5` stayed unchanged for more than 8 seconds; right after
`systemctl start usbmuxd` it went back to 4. **usbmuxd is the process that
changes the configuration.**

And the two **need not conflict**: configuration 5 contains both interface 1
(`0xFF/0xFE` = usbmux) and interface 2 (`0xFF/0x2A` = QuickTime). usbmuxd could
work perfectly well in configuration 5; it just chooses 4 itself.

Two hard constraints follow:

1. **The configuration cannot be changed while usbmuxd holds an interface.**
   Every `libusb_set_configuration` returns `LIBUSB_ERROR_BUSY`. The only usable
   window is the roughly 26 ms after the device re-enumerates and before usbmuxd
   claims it.
2. **0x52 `wIndex=2` only triggers re-enumeration the first time it takes
   effect.** Sending it again once configuration 5 exists is a no-op
   (`acknowledged=yes`, but the device does not drop off), so no new window can
   be obtained.

**Not yet verified**: after the QuickTime endpoint was claimed successfully
(achieved with usbmuxd stopped), the device **sent not a single byte**
(`bulk reads: with_data=0`). Possible causes were not yet told apart: a locked
screen, not trusted, or iOS refusing to start Valeria because, with usbmuxd
stopped, there was no lockdown session.

#### usbmuxd and the capture configuration exclude each other (measured both ways)

- **We claim first**: after claiming interface 2 of config 5 and then starting
  usbmuxd, the configuration stays at 5. A claimed interface really does make
  someone else's `set_configuration` get BUSY. But usbmuxd's own log says
  `Could not set configuration 4 for device 3-33: LIBUSB_ERROR_BUSY`,
  and then it **gives up outright and does not add the device** (the
  environment report shows `state=1` = UsbPresentNoMux).
- **usbmuxd connects first**: after its `Connected to v2.0 device 1`, every one
  of our `set_configuration` calls gets BUSY.

Conclusion: **usbmuxd 1.1.1 insists on the configuration it chose itself (4 on
this machine), and drops the device entirely if it cannot get it.** Yet
configuration 5 actually contains both interface 1 (`0xFF/0xFE` mux) and
interface 2 (`0xFF/0x2A` AV); the two could coexist, usbmuxd just refuses to
use configuration 5.

#### A clean sequence (usbmuxd masked, no race)

After replugging the cable to get a clean state (4 configurations),
`systemctl mask usbmuxd` stopped udev from starting it, and the full sequence
was run again:

```
0x52 acknowledged     : yes
recovery              : ready=yes set_attempts=1 overwrites=0 claim_attempts=1
endpoints             : config=5 interface=2 alt=0 in=0x84 out=0x03
clear_halt            : ok
recover_handshake     : ok
ping write            : failed (LIBUSB_ERROR_TIMEOUT (-7))   ×12
bulk reads            : with_data=0 bytes=0 packets=0
```

Configuration trace (sampled every 0.12 s):

```
14:36:38.440  numcfg=4  cfg=(empty, i.e. unconfigured)  ← udev's bConfigurationValue="0" is observable
14:36:40.316  numcfg=5  cfg=5                ← our set succeeds; unchanged for the next 25 s
```

**So the USB and configuration side works end to end**: 0x52 takes effect, the
device re-enumerates, we win the window (first try without a race),
set_configuration takes effect and holds, the claim succeeds, and the endpoints
are right. **The race was never the real blocker.**

**The real blocker: iOS does not serve the Valeria endpoints.** Bulk OUT writes
always return `LIBUSB_ERROR_TIMEOUT`, and bulk IN gets zero bytes in 25 s. The
screen was unlocked and the computer trusted (confirmed by the user), with or
without usbmuxd.

The reference implementation's protocol notes give a key clue: of the 4 bulk
endpoints in the AV configuration, **"2 are for talking to usbmuxd on the
device, the other 2 send and receive AV data"**. On this device the 4 endpoints
are split across two interfaces (interface 1 = mux, interface 2 = AV). The
strongest hypothesis from this: **iOS only starts Valeria when the host is also
serving the device-side mux channel in the same configuration.** On Windows,
Apple's usbmux driver does that within the same configuration; on Linux,
usbmuxd refuses to use configuration 5, so that channel is never set up, which
would explain everything observed so far.

All of the above was on **iPadOS 27 Beta 4**, not rechecked on a release build
or an iPhone.

#### iPhone 16 Pro measurement (iOS 27 Beta 4): the device sent a PING

Device `05ac:12a8`, udid `00008140-00046DE20111801C`. After 0x52 took effect, a
new configuration 5 `PTP + Apple Mobile Device + Valeria` appeared; its
interface 2 (`0xFF/0x2A`) endpoints are **in=0x86 / out=0x05** (0x84/0x03 on
the iPad, so endpoint numbers must be read from the descriptor, not hard-coded).

**The breakthrough**: in the run where the sequence "0x52 → re-enumerate → set
config 5 → claim" had just completed:

```
handshake state       : 1        ← moved on from WaitingForPing
bulk reads            : with_data=1 bytes=16 packets=1
```

The 16 bytes are exactly the PING packet described in the reference notes
(magic `676E6970` = "ping"). **The device sent a PING on its own, this project's
QuickTime parser decoded it correctly on Linux, and the protocol state machine
moved on.** The iPad Air M3 had never sent a PING.

This seemed to confirm that **iOS only arms the Valeria endpoints in a short
window after the configuration switch.** With configuration 5 in a stale,
already-active state, the device sends nothing. (The iPad difference turned out
to have another cause; see below.)

#### The race window is only 14 ms, so set and claim must be atomic

Exact timing with usbmuxd running:

```
14:51:18.391  our set_configuration(5)     → applied=true
14:51:18.405  our claim_interface(2)       → LIBUSB_ERROR_BUSY
14:51:18.406  usbmuxd: Connected to v2.0 device 1
```

Those 14 ms were spent in the shared open path, which enumerates every Apple
device and opens each one to read its serial. Hence the new
`ClaimedQuickTimeInterface` in `Transport/LinuxUsbConfiguration`: on **one
handle** it does open → set_configuration → find the `0xFF/0x2A` interface in
the active configuration descriptor → claim, with no re-enumeration in between.
It has its own bulk read/write and control requests and is deliberately not
built on `QtUsbConnection`, because that class's open path is exactly why we
lost the race.

For a while Linux also **did not send `clear_halt`**, on the grounds that
`CLEAR_FEATURE(ENDPOINT_HALT)` resets the host-side data toggle and might put
the OUT pipe out of step with a freshly armed endpoint. **The reference
implementation overturned that judgment and it was withdrawn**; see the
item-by-item comparison below. Both endpoints get it now, and `--no-clear-halt`
remains as a comparison switch.

#### Item-by-item comparison with the reference implementation (`quicktime_video_hack`)

An offline comparison to see whether we had missed a step in the sequence.
Three conclusions, two of which overturned my own earlier judgments.

**① The `0x52` wLength hypothesis was wrong and is dropped.** I had suggested
"the reference passes a data buffer, we pass `nullptr, 0`, so wLength differs".
The source shows both of its paths use `response := make([]byte, 0)`: **a
zero-length slice, so wLength is 0 too, exactly like ours**.

```go
val, err := device.Control(0x40, 0x52, 0x00, 0x02, response)  // enable
val, err := device.Control(0x40, 0x52, 0x00, 0x00, response)  // disable
```

**② The reference's disable is a loop of 20**, reselecting the usbmux
configuration after each one; enable is sent once. That matches our measurement
that "disable is acknowledged immediately, but the configuration takes on the
order of a minute to disappear": they grind that delay away with retries.

**③ The reference sends `CLEAR_FEATURE(ENDPOINT_HALT)` to both endpoints**, and
it is the **only** control transfer before it starts streaming:

```go
usbDevice.Control(0x02, 0x01, 0, uint16(inboundBulkEndpointAddress), make([]byte, 0))
// and once for the outbound endpoint
```

`0x02` = host→device / standard / **endpoint recipient**, exactly the request
`libusb_clear_halt` sends.

**This overturned my earlier change to "not send clear_halt on Linux".** That
change rested on a HYPOTHESIS (resetting the data toggle puts a freshly armed
OUT pipe out of step with the device), while a working implementation does the
exact opposite and puts it on the mandatory path before streaming. It was
restored and is sent by default, with `--no-clear-halt` kept for A/B tests on a
real device. **That A/B test has been done and is decisive**: without
clear_halt not a byte arrives; with it, the PING comes. See the section below.

**Verified: `CLEAR_FEATURE(ENDPOINT_HALT)` is a required step.** The earlier
"data toggle out of sync" hypothesis for the OUT timeouts was half right:
clear_halt really was the missing step, but what it fixes is **IN producing no
data at all**; the OUT timeouts after the first write are a different problem,
see below.

Parts confirmed to match, needing no change: find the interface by subclass,
not by index; select alt setting 0 at claim time, with no separate
SET_INTERFACE; the host waits passively for the ping and does not send first;
frames are read with a 4-byte little-endian length prefix, and **the length
includes itself** (so the payload is `length - 4`).

#### Still unresolved

**The handshake stops after the first exchange**, the same on both devices:
after receiving the device's 16-byte PING and successfully writing the first
outbound message, IN gets no more data and every later write returns
`LIBUSB_ERROR_TIMEOUT`. The leading hypothesis was that our reply to the PING
is not accepted and the device tears down the Valeria session because of it
(since both directions stop at once). **No particular device is needed; the iPad
can be used to continue.**

#### The decisive experiment: the iPad is not incompatible, we missed `clear_halt`

**What this section said earlier, that "the iPad Air M3 does not arm Valeria
because iPadOS behaves differently from iOS", was wrong and is withdrawn.** That
conclusion rested on an uncontrolled variable: the iPhone run **did** send
`clear_halt`, the iPad run **did not** (it had just been removed on a wrong
hypothesis). The device was not the only difference.

With `clear_halt` restored, **the same iPad, the same code, usbmuxd masked the
same way**, run again:

```
clear_halt            : both endpoints
handshake state       : 1                              ← past WaitingForPing(0)
handshake kick        : ok
bulk reads            : with_data=1 bytes=16 packets=1 ← the 16-byte PING arrived
outbound writes       : ok=1 failed=0                  ← one write succeeded
handshake final state : 4 (Stopping)
```

Compare the previous run (the only difference being no clear_halt):
`bulk reads: with_data=0 bytes=0 packets=0`, `handshake final state: 4` but it
never left state 0.

**Conclusion: `CLEAR_FEATURE(ENDPOINT_HALT)` is a required step, not an optional
recovery measure.** Without it not a single byte arrives. The reference was
right to put it as the only control transfer before streaming, and my earlier
hypothesis that "resetting the data toggle puts a freshly armed OUT pipe out of
step" was wrong. **The iPad Air M3 and the iPhone 16 Pro behave the same; both
get into the handshake.**

#### The second mistake: the tool broke upstream's guards on "recovery"

The previous section said "next, check the reply to the PING", but a more basic
problem turned up first. Upstream `CaptureSession.cpp` guards that recovery
sequence three ways:

```cpp
if (!ping_recovery_attempted &&
    protocol.state() == quicktime::SessionState::WaitingForPing &&   // only while the device has not spoken
    now >= ping_recovery_deadline) {
    ping_recovery_attempted = true;                                  // once only
    if (newly_activated_libusb0)                                     // the control kick only on the libusb0 path
        usb->recover_handshake();
    usb->write(quicktime::make_ping(), 1000);
}
```

The headless tool broke all three: it sent the `0x40/0x40` control kick
unconditionally (we are on libusb1, where upstream **never sends it**), resent
an unrequested PING every 2 seconds, and ignored the state. So in that
successful run, after the handshake had reached `WaitingForAudioClock`, at
second 3 we injected a vendor control request into a live session and then
started flooding PINGs. **That was the prime suspect for "the first write
succeeds, everything after times out, and the device goes quiet"**, rather than
wrong protocol bytes.

The tool was changed back to upstream's three guards, and the control kick
became an explicit `--control-kick` switch.

#### The device can get stuck with a capture configuration that will not go away; only a restart helps

- `0x52 wIndex=0` was **sent 36 times in 180 seconds, all 36 acknowledged**, and
  `bNumConfigurations` stayed at 5.
- Then letting usbmuxd run normally (it picks configuration 4) and waiting
  another 2 minutes: still 5. So the hypothesis that "someone must
  SET_CONFIGURATION back to a normal configuration for it to drop" **does not
  hold either**.
- In this state `--no-cycle` (claiming the existing configuration directly) does
  not work either: 5 sets and 5 claims all fail, `active_config` stays at 4,
  `overwrites=0`.

That is, the device neither drops the capture configuration nor lets it become
the active one. Replugging is known not to reset it, and disable is
acknowledged but has no effect: **restarting the device is the only way out**
(after a restart it measured `numcfg=4 active=4` again).

A tool improvement along the way (from the reference, whose disable is a loop
of 20): during the reset wait it now resends disable every 5 seconds and reports
how many were sent and acknowledged, rather than sending once. The "36" above
was measured with this.

#### Rechecked after a restart: the guard fix was right, but it was not the cause

Run again after a restart, with the guard fix:

```
recovery              : ready=yes set_attempts=2 overwrites=0 claim_attempts=2
clear_halt            : both endpoints
handshake state       : 1
ping attempts         : 0          ← no more kick, no more unrequested PINGs
outbound writes       : ok=1 failed=0
bulk reads            : with_data=1 bytes=16 packets=1
```

`ping attempts : 0` shows the guards work: once the state leaves
`WaitingForPing`, the recovery sequence no longer fires. There are no write
timeouts either, because we no longer write at random.

**But the handshake still stops at `WaitingForAudioClock`.** The device sends
one PING, accepts our reply, then says nothing for 40 seconds; `SYNC CWPA` never
comes. So **the hypothesis that "the control kick broke the session" is
overturned too**: it was a real bug worth fixing, but not the current blocker.

#### Checked: the byte order of the packet magic is right; do not "fix" it

`fourcc('p','i','n','g')` in Apple's display order equals `0x70696E67`, and
`append_u32_le` writes it out little-endian, so the bytes on the wire are
`67 6E 69 70`, which **looks like "gnip"**. The comment in the header is about
exactly this.

The parser is the judge: `read_u32_le` + the same `fourcc` constant, and it
**really did recognize the PING the device sent** (the state moving from 0 to 1
is the proof). Both sides use the same convention and it matches the device, so
the convention is correct. "Fixing" it to ASCII order would break a protocol
that already works on Windows.

#### A noted difference from the reference (only matters after CWPA)

After receiving `SYNC CWPA`, the reference **sends `ASYN HPD1` twice in a row**
(`WriteDataToUsb(deviceInfo)` is called twice, and the log prints twice); we
send it once. We could not get that far yet, so it is just noted.

#### The next variable to test, whether the screen is unlocked, is ruled out

Xingyi confirmed the device **was never locked during the runs**. So unlocking
is not the variable; ruled out.

#### Confirmed: iOS serves only one Valeria session per boot

Two runs back to back after a restart; **both claims succeeded**, so this is not
a race or timing problem:

```
===== run 1: first session after the restart =====
recovery              : ready=yes set_attempts=2 claim_attempts=2
clear_halt            : both endpoints
inbound               : 16 bytes
  10 00 00 00 67 6e 69 70 00 00 00 00 01 00 00 00     ← the device's PING
outbound              : 16 bytes
  10 00 00 00 67 6e 69 70 00 00 00 00 01 00 00 00     ← our reply
handshake state       : 1
bulk reads            : with_data=1 bytes=16 packets=1

===== host port reset =====  numcfg=5 active=1

===== run 2: second session in the same boot =====
recovery              : ready=yes set_attempts=1 claim_attempts=1
clear_halt            : both endpoints
bulk reads            : with_data=0 bytes=0 packets=0     ← zero bytes
```

**Conclusion: the first session gets a PING; a second one in the same boot is
silent.** That explains all of the day's "results do not repeat", and also why
the capture configuration became impossible to remove: iOS keeps a half-open
session. Inference: **our teardown never took effect.**

#### By-product one: the byte order convention is confirmed on the wire

The device's PING is `10 00 00 00 67 6e 69 70 ...`: the magic bytes really are
`67 6e 69 70` ("gnip"), exactly what the `fourcc` display order +
`append_u32_le` produce. Our reply is **byte-for-byte identical** to the
device's PING. This went from "reasoned from the code" to "measured on the
wire"; leave it alone.

#### By-product two: the Valeria interface's endpoint layout is closed; there is no wrong pair to pick

The full layout of configuration 5
(`iConfiguration 10 = "PTP + Apple Mobile Device + Valeria"`):

| Interface | Class/subclass/protocol | alt | Endpoints |
|---|---|---|---|
| 0 | 06/01/01 Imaging PTP | 0 | 0x01 OUT, 0x81 IN, 0x82 INT |
| 1 | FF/FE/02 usbmux | 0 | 0x02 OUT, 0x83 IN |
| **2** | **FF/2A/FF Valeria** | **0 only** | **0x84 IN, 0x03 OUT, 512 B each** |
| 3 | 02/0D Communications | 0 | none |
| 4 | 0A/00/01 CDC Data | 0 / 1 | none in alt 0; alt 1 has 0x85 IN etc. |

The Valeria interface has **only one alt setting and only two bulk endpoints**,
so `interface=2 alt=0 in=0x84 out=0x03` is the only possible choice. The
hypothesis "the reference notes mention 4 bulk endpoints, so we may have picked
the wrong pair" is **ruled out completely**.

#### Root cause found: usbmuxd 1.1.1 pins the configuration number to 4

**This makes all the earlier speculation about a lockdown protocol stack moot,
and the fix is much cheaper.**

First, what is the arrangement on Windows?
`src/App/Services/IPhoneFilterDriverService.cs` checks three things:

```csharp
service == "usbccgp"                       // Microsoft's composite parent driver, kept as is
UpperFilters contains "libusb0"            // our access is only an upper filter
LowerFilters contains "AppleLowerFilter" / "AppleKmdfFilter"   // Apple's filters kept as is
```

That is, **on Windows Apple's driver stack stays complete, and libusb0 only adds
an upper filter for extra access**. AMDS's lockdown session stays alive while
we talk at the same time. This also explains Xingyi's observation that backends
like UsbDk are incompatible with Apple's drivers on Windows: they **replace** the
driver rather than adding a filter.

The corresponding arrangement on Linux is naturally possible: **usbmuxd takes
interface 1 (`FF/FE`) and we take interface 2 (`FF/2A`), two different
interfaces of the same configuration 5**, which the kernel allows.

So why did it not work? Look at `src/usb.c` in usbmuxd **1.1.1**:

```c
int desired_config = devdesc.bNumConfigurations;
if (desired_config > 4) {
    desired_config = 4;          // ← this line
}
```

With the capture configuration present, `bNumConfigurations = 5`, so
`desired_config` should be 5, but **this clamp forces it back to 4**. usbmuxd
therefore always tries to take configuration 4, gives up on the device if it
cannot, and the lockdown session never exists.

usbmuxd **master** changed this long ago. It has a `guess_mode()` that
recognizes Valeria specifically:

```c
if(intf->bInterfaceClass == INTERFACE_CLASS &&
   intf->bInterfaceSubClass == 42 &&        // 0x2A
   intf->bInterfaceProtocol == 255) {
    has_valeria = 1;
}
...
usbmuxd_log(LL_NOTICE, "Found Valeria and Apple USB Multiplexor in device %i-%i configuration 5", ...);
```

And `set_valid_configuration()` walks the configurations **from highest to
lowest** (`for(j = bNumConfigurations ; j > 0 ; j--)`), so with the capture
configuration present it picks **configuration 5**, claims only its own
interface 1, and leaves interface 2 to us.

**That is exactly the Linux equivalent of the Windows arrangement.**

#### Conclusion and cost

- **No lockdown protocol stack needs writing.** That route (USBMUX version
  handshake → 62078 → pair record TLS) assumed "coexistence is impossible on
  Linux", and the only reason coexistence failed is that one clamp in usbmuxd
  1.1.1.
- The fix is a **version requirement**, not a patch: upstream still has no tag
  after 1.1.1, so only git master will do. Arch's AUR has `usbmuxd-git`
  (`1:1.1.1.r47.g049877e`); commit `049877e` (2023-04-21) was checked and does
  contain `guess_mode` / `has_valeria`.
- **The cost has to be stated clearly**: replacing the system usbmuxd affects
  **all** iOS device access on the machine (libimobiledevice, GNOME's photo
  import, Steam and so on all go through it). It can be rolled back
  (`pacman -S extra/usbmuxd` reinstalls it), but it is a change to a system
  component and needed Xingyi's consent.
- Effect on releases: the Linux version's documentation must say "needs a
  Valeria-aware usbmuxd (git master or later)". That is much cleaner than
  asking users to install a privately patched build.

#### Two propositions, only one of them proven

They need to be kept apart, since I mixed them in the previous round:

1. **Proven (at the code level)**: usbmuxd 1.1.1 clamps `desired_config` to 4,
   so it **cannot** coexist on configuration 5.
2. **Not proven**: iOS needs a live lockdown/mux session before it sends
   `SYNC CWPA`.

If 2 were false, a newer usbmuxd would **not help at all** with our hang, and
the real cause would still be unknown. So the experiment pays off either way:
if it hits, the problem is fixed; if it misses, a whole branch is cheaply cut
off.

#### The experiment environment is ready, without changing the system

usbmuxd git master was built locally in `/tmp/ipm_muxd` (`1.1.1-git-3ded00c`,
`--prefix=/tmp/ipm_muxd/prefix`), **not installed into the system, pacman
untouched**. That is lighter than installing the AUR package: mask the system
usbmuxd for the test, run ours in the foreground, unmask afterwards, and
nothing is left behind.

#### Packaging: options and their costs (for Xingyi to decide)

Xingyi suggested that "the client could ship its own usbmuxd". The constraint:
**usbmuxd is a singleton by design**. It owns `/var/run/usbmuxd`, is activated
by udev, and even has `--exit`/`-X` to make a running instance quit. Two
instances would fight over the same devices.

**Option A: require the system usbmuxd to be Valeria-aware.**
Pros: nothing to bundle, a single daemon, matches Linux packaging conventions,
other iOS tools keep working.
Cons: **upstream still has no release containing this code** (1.1.1 from 2020
is the latest tag), so users of stable Debian/Ubuntu/Fedora cannot satisfy it;
in practice it blocks most distributions for a long time.

**Option B: ship our own usbmuxd and run it during capture.**
This is what the test script does now: stop and mask the system daemon → run
ours → restore on exit.
Pros: works whatever version the distribution ships; self-contained.
Cons: **every other iOS tool on the machine stops working while we run** (photo
import, libimobiledevice…); stopping the system service needs root; udev must
be kept from restarting the system copy; and we have to build and maintain a
GPL daemon ourselves.

**Option D: no usbmuxd; speak mux/lockdown ourselves.** Only worth it if
proposition 2 holds and both A and B are unacceptable; the cost is that whole
USBMUX + 62078 + pair record TLS stack.

**Leaning A, with B as the fallback**, not out of packaging purism but because
of this project's own established stance. A comment in
`IPhoneFilterDriverService.cs` says it plainly:

> The WPF process intentionally never installs or mutates drivers.

The Windows side **checks driver state and tells the user** rather than
silently replacing anything. The Linux equivalent is **detecting usbmuxd's
capabilities and explaining them in the environment report**, not silently
replacing the user's daemon. Offering B as an optional mode for distributions
that cannot meet A is reasonable, but it should not be the default.

**This decision could wait for the experiment**: if proposition 2 were false,
the whole discussion would be moot.

(Outcome: the portable build ended up shipping a usbmuxd built from pinned git
commits, installed only when the user runs `setup-usbmuxd.sh`, which replaces
the system copy through a systemd drop-in and a udev rule override. See
[LINUX_APP.md](LINUX_APP.md).)

#### Verified: with a Valeria-aware usbmuxd the whole chain works

usbmuxd git master (`1.1.1-git-3ded00c`, built locally in `/tmp/ipm_muxd`,
**not installed into the system**) running in the foreground with the system
copy masked; then `--enable-only` sends `0x52 wIndex=2`, and `--no-cycle`
claims interface 2:

```
handshake state       : 2          ← Negotiating
handshake state       : 3          ← Streaming
video                 : samples=849 bytes=55087418 parameter_sets=yes
audio                 : packets=1164 bytes=4767744
outbound writes       : ok=961 failed=0
bulk reads            : with_data=2096 bytes=60660996 packets=2127
video frames (protocol): 849
```

**849 frames of real video (55 MB of H.264), 1164 audio packets, all 961
outbound writes succeeded, zero failures.** The handshake went all the way from
`WaitingForPing(0)` to `Streaming(3)`.

Proposition 2 (iOS needs a live lockdown/mux session before it sends
`SYNC CWPA`) **holds**. The session is visible directly in usbmuxd's log:

```
connection_teardown dev 2 sport 10 dport 62078
```

`62078` is the lockdown port. So what AMDS provides on Windows is provided on
Linux by a Valeria-aware usbmuxd, as long as it is willing to stay on
configuration 5.

#### What was written to disk is real

```
ffprobe gitmux.h264 → codec=h264 2360x1640 pix_fmt=yuvj420p nb_read_frames=849
ffprobe gitmux.wav  → pcm_s16le 48000 Hz 2ch
```

Frame 120 converted to PNG shows the iPad's home screen itself: the clock,
notes, photos and weather widgets, the Dock, the page dots, 2360×1640
landscape.

Then the real device's stream was fed back into our own decoder and renderer:

```
decoder : h264 (libavcodec vaapi) output=nv12 hardware=yes   frames: 300/300
first frame : 2360x1640 stride=2360 bytes=5805600 format=nv12
colour  : primaries=bt709 transfer=srgb matrix=bt709 range=full hdr=no
renderer: vs CPU colour maths mean=0.870 worst=158 → PASS
exported surface : memory_fd=65 done_fd=66 free_fd=67 vk_format=37
```

Note the color line: `transfer=srgb` and `range=full` are not our fallback
defaults but were **read from the VUI of the device's stream**, so the color
merging logic really works as designed rather than applying defaults
throughout.

**With that, the whole M1 chain closes on real device data**: USB capture →
decoding (VAAPI) → libplacebo rendering → exported FD. Only importing the FD
into the Avalonia window (WP6) remained.

#### Done: the system switched to usbmuxd-git, and capture needs no action at all

With Xingyi's authorization, the distribution's `usbmuxd 1.1.1-4` was removed
and the AUR's `usbmuxd-git 1:1.1.1.r72.g3ded00c-1` installed with paru
(`pactree -r usbmuxd` showed no reverse dependencies, so the replacement was low
risk; `--noconfirm` cannot install a conflicting package, so `pacman -R` came
first).

Afterwards the system usbmuxd took care of things by itself:

```
Found Valeria and Apple USB Multiplexor in device 3-59 configuration 5
Switching device 3-59 mode to 1
Found usbmux interface for device 3-59: 1
Changing configuration of device 3-59: 4 -> 5        ← it chose configuration 5 itself
Connected to v2.0 device 1 ... serial 00008122-000161993C98401C
```

Then, **with nothing masked, no 0x52 sent and no device restart**, straight to
`--no-cycle`:

```
configuration_was_set : no (already active)      ← we did not send a single SET_CONFIGURATION
recovery              : ready=yes set_attempts=0 claim_attempts=1
clear_halt            : both endpoints
handshake state       : 1 → 2 → 3
video                 : samples=697 bytes=41818146 parameter_sets=yes
audio                 : packets=928 bytes=3801088
outbound writes       : ok=789 failed=0
```

The `set_attempts=0` line is the point: **usbmuxd picks the configuration and
we only claim interface 2**. That is the Linux equivalent of the AppleUsbFilter
arrangement on Windows, achieved with a distribution component rather than by
racing for it.

#### The "one session per boot" limit went away

Without a restart or masking, two more runs in a row: the second went cleanly
through `1 → 2 → 3`, 251 frames in 10 seconds (about 25 fps), no write
failures. **So that limit was a consequence of the half-open session**; once
sessions are set up and torn down properly, it disappears.

#### A small new problem: starting right after the previous run hits that run's teardown

The first of two back-to-back runs ended at `handshake state : 5` (Stopped)
with only 8 samples, and 3 of the packets in `bulk reads` were data from the
tail of the previous run. That is, **a new session was opened while the
previous one's teardown was still in flight**. The next step was a settle/drain
at startup: consume what is left in the pipe before reading, and make sure the
protocol state is `WaitingForPing`. This is easy to test now, since the device
no longer needs restarting.

#### On "how users get a usbmuxd that works"

The experiment used a local build run in the foreground with the system unit
masked, **without changing the system**. The packaging options are in the
section above; with measured results the criterion is now clear: **it must be a
Valeria-aware usbmuxd; 1.1.1 will not do.** The test is that usbmuxd's log shows
`Found Valeria and Apple USB Multiplexor in device ... configuration 5`,
and our handshake gets from `WaitingForAudioClock` to `Negotiating`.

#### The remaining problem, and why it was hard to iterate on

(Written before the usbmuxd root cause was found.) Even the first session after
boot stopped at `WaitingForAudioClock`: the device sends a PING, we reply with a
byte-identical PING, the write succeeds (the URB completing means the device
ACKed), and then `SYNC CWPA` does not come.

The wiring had been ruled out completely: right interface, right endpoints,
claim succeeded, `clear_halt` succeeded, reply bytes correct. So the problem lay
in session semantics.

#### Tested: having usbmuxd running did not help (but that round could not falsify the lockdown hypothesis)

A run **without masking usbmuxd** (the first session after a restart, with the
fixed guards and clear_halt): the result was **exactly the same** as when
masked. The PING comes in, a byte-identical reply goes out, then silence.

But it **did not really test that hypothesis**, because usbmuxd never set up a
session on configuration 5. Its log:

```
17:35:30 Removed device 1 on location 0x30037     ← its session died when we re-enumerated
17:35:30 usbmuxd shutting down                    ← restarted because of -z/socket activation
17:35:30 usbmuxd v1.1.1 starting up
17:35:30 Could not set configuration 4 for device 3-56: LIBUSB_ERROR_BUSY
17:35:30 Initialization complete                  ← gave up on the device
```

So that round's environment was in effect "no mux session". **A real test
needs a live mux session on interface 1 of configuration 5**, and usbmuxd 1.1.1
will not do that: `usbmuxd --help` has no "do not change the configuration"
switch, only `-p/--no-preflight` (turns off the lockdownd preflight), which is
not what we need.

#### Estimate correction: speaking mux ourselves is not "a hundred-line probe"

The earlier estimate of about a hundred lines for "claim interface 1, send a
usbmux `ListDevices` and see how iOS reacts" **was wrong**. `ListDevices` is an
API of the usbmuxd **daemon**, not something on the USB wire. On the wire you
need USBMUX's own version handshake → a TCP-like channel to lockdown port 62078
→ TLS with the pair record from `/var/lib/lockdown`. That is a whole protocol
stack, not a probe.

#### Windows baseline measured: same device, same OS version, Windows shows a picture

Xingyi tested the upstream release on a Windows machine with the same iPad Air
M3 (iPadOS 27 Beta 4): it **can mirror and control**, but **not reliably**:
sometimes only one frame arrives before it freezes and drops, sometimes it
keeps going, but "it always gets at least one frame". He also noticed the cable
connection was flaky and dropped easily.

**So Windows is not a clean baseline, and that has to be remembered.** It still
rules out the protocol itself, and the two sides fail at **different** points:

| | How far it gets | Reliability |
|---|---|---|
| Windows | **At least one frame every time**: past CWPA, HPD1 and format negotiation, real video samples received | Hit and miss |
| Linux | **Never once past the ping exchange**; `SYNC CWPA` never arrives | All three real first sessions stopped at the same place |

A cable that lets Windows finish negotiation **every time** is unlikely to make
Linux die at the very first step **every time**. So the cable is a **confirmed
confounder**, but it cannot explain this qualitative difference.

**This rules out "iPadOS 27 changed the Valeria handshake"**: the problem is
not in the protocol itself, still less in `CaptureSession.cpp` /
`QuickTimeSession.cpp`, which are **one shared copy** on both platforms and
work on Windows. The difference can only be in the Linux transport
environment.

That narrowed it to two possibilities:

1. **Who else is on the bus.** Windows uses the AppleUsbFilter + libusb0 filter
   driver path, where AMDS's lockdown session and our capture **coexist**: the
   filter driver sits underneath and both can talk. On Linux
   `libusb_claim_interface` is exclusive and usbmuxd is pushed out entirely (it
   even gives up the device). That is the lockdown hypothesis, now the leading
   one.
2. **The backend difference itself.** Upstream Windows defaults to the libusb0
   filter backend; a code comment says "libusb1/UsbDk need an explicit clear
   halt; the libusb0 filter backend historically did not".

**Next steps ordered by cost, cheapest first:**

1. **Try another cable.** Free. Since the cable is confirmed flaky, it taints
   all data from both platforms. If Linux gets CWPA with another cable,
   everything above needs rethinking, and better to find that out now than
   after writing a lockdown stack.
2. **Capture a USB trace on Windows.** It shows directly what the host sends
   after the ping exchange and whether there is lockdown traffic on interface 1.
   The flaky cable makes it more valuable, not less: a trace tells apart "USB
   link-layer errors/stalls" and "a clean protocol flow missing a step", which
   need entirely different fixes.

#### Iteration cost

**Every experiment needed a device restart**; that was the real cost at the
time, and why teardown had to be fixed: once a session can be closed cleanly,
each boot no longer offers only one attempt.

The same command, the same clean starting point (`count=4`), usbmuxd masked the
same way, `clear_halt` sent to both endpoints the same way, the claim
succeeding the same way: **one run got a PING, the next got zero bytes**.

| Run | Prior state | Method | set/claim count | Result |
|---|---|---|---|---|
| A | Device just restarted | cycle | 2 / 2 | **PING arrived**, state went to 1 |
| B | After replugging the cable | cycle | 1 / 1 | Zero bytes |
| C | After a host-side port reset | `--no-cycle` | 1 / 1 | Zero bytes |

**The only round that got a PING was the first attempt right after a device
restart.** Both zero-byte runs happened within the same boot, after a Valeria
session had already been opened that day. This observation led to the confirmed
conclusion above.

#### A useful by-product: a host-side port reset makes the claim reliable

After `echo 0 > /sys/bus/usb/devices/<port>/authorized` and then `echo 1`, the
capture configuration is **still there** (`numcfg=5`), but the active
configuration goes back to 1, and `--no-cycle` then **claims on the first try**
(`set_attempts=1 claim_attempts=1 configuration_was_set=yes`), with no 0x52
loop at all.

So **the 180-second disable/reset wait is not needed to get the interface.**
That matters a lot for iteration speed: every experiment used to cost 180
seconds, and now it does not.

It also reconfirms the limits of resetting: a host-side port reset like
deauthorize/reauthorize **also** does not remove the capture configuration.
Four ways of removing it are now disproven: replugging, a host port reset, 36
acknowledged `0x52 wIndex=0` requests, and letting usbmuxd pick a normal
configuration. **Only restarting the device works.**

#### A factual correction on "how to reset"

The earlier note that "replugging the cable returns the device to its base set
of configurations" **was wrong**. Measured on both devices: **the capture
configuration survives replugging**. The only thing that makes it go away is
`0x52 wIndex=0`, and that request is acknowledged immediately while the
configuration only really disappears **on the order of a minute** later. So:

- Replugging is not a reset.
- The reset before each run must be "send disable → poll until the
  configuration count drops back", which is why the tool's wait is capped at
  180 seconds.

This correction matters: it explains the many earlier "0x52 acknowledged but no
re-enumeration" runs. In those runs the capture configuration was still there,
so wIndex=2 was a no-op and there never was a window.

P1 build result: the 5 portable translation units of `src/Core` (Protocol /
Media / CoreMedia / H264) build `libiPhoneMirror.Core.so` with both GCC 16.2 and
Clang 22.1, and `ctest` passes 3/3 (`OutputModeStateTests`,
`UsbConfigurationRestorePolicyTests`, `DnsSdRegistrationPolicyTests`). All
Windows-side targets are trimmed per platform, with no behavior changes.

### WP5-A: libavcodec video decoder (passed, no device needed)

`src/Core/src/Media/LinuxFFmpegVideoDecoder.{h,cpp}` implements `IVideoDecoder`,
replacing the stub in the old `LinuxMediaStubs.cpp` that threw "not implemented
yet". That file was renamed `LinuxMediaBackends.cpp` and now only chooses the
platform; `materialize_gpu_frame` was split out into `LinuxSharedGpuFrame.cpp`,
because every target linking `VideoFrameCopy.cpp` needs it while only the
library needs the two factories, and combining them would drag PipeWire into
tools that never play sound.

Three decisions that are not the library defaults:

- **Slice threads, not frame threads.** Frame threading trades "output a few
  frames later" for throughput, and the whole point of mirroring is that the
  screen on the desk and the window on the monitor move together. For the same
  reason `AV_CODEC_FLAG_LOW_DELAY` is set.
- **Annex-B extradata.** The parameter sets in the format description are plain
  NAL units already, and libavcodec's H.264/HEVC decoders accept a parameter
  set stream separated by start codes, so no avcC/hvcC is assembled; that would
  just be one more serialization to get wrong.
- **Color follows the QuickTime format description.** The VUI parsed by
  libavcodec only fills what the format description leaves empty, and the
  remaining gaps get the **same, item by item,** fallbacks as the Windows
  decoder (primaries→bt709, transfer→bt709,
  matrix→`height >= 720 ? bt709 : bt601`, range→limited). So a frame reaches
  the renderer with the same color metadata on both platforms.

The output format is P010 if `bit_depth_luma > 8 || bit_depth_chroma > 8`,
otherwise NV12, the same criterion as `prefer_p010` on Windows. Odd widths and
heights are rounded down to even (4:2:0 chroma cannot address half a pixel);
every Apple capture geometry measured so far is even, so this only guards
against malformed streams.

#### Acceptance: byte-identical to ffmpeg's own output

`src/Core/tools/LinuxDecodeProbe.cpp` (always built on Linux, needs no device,
changes no state) reads an MP4 and feeds each `AVPacket` straight to
`decode()`. **Packets in the container are already length-prefixed AVCC
samples, the same shape a connected iPhone sends**, so this path is the capture
path. Parameter sets come from `avcC`, matching the parameter sets in the
format description. libavformat is linked only into this tool, not into Core:
on the capture path samples come from USB, and the library has no reason to
know about containers.

8 bit / NV12:

```
input                 : probe.mp4 1170x2532 depth=8 nalu_length_size=4 sps=1 pps=1
decoder               : h264 (libavcodec slice-threaded software) output=nv12
samples               : 120        frames : 120
first frame           : 1170x2532 stride=1170 bytes=4443660 format=nv12
colour                : primaries=bt709 transfer=bt709 matrix=bt709 range=limited hdr=no
```

10 bit / P010:

```
input                 : p010.mp4 640x360 depth=10 nalu_length_size=4 sps=1 pps=1
decoder               : h264 (libavcodec slice-threaded software) output=p010
samples               : 30         frames : 30
first frame           : 640x360 stride=1280 bytes=691200 format=p010
colour                : primaries=bt709 transfer=bt709 matrix=bt601 range=limited hdr=no
```

Both `bytes` values add up (`1170*2532*3/2` and `640*360*3`), and
`matrix=bt601` is the `height < 720` fallback at work.

The hardest evidence is a **byte-for-byte comparison**:

```sh
ffmpeg -i probe.mp4 -pix_fmt nv12   -f rawvideo reference.nv12
ffmpeg -i p010.mp4  -pix_fmt p010le -f rawvideo ref.p010
cmp out.nv12 reference.nv12   # identical (533,239,200 bytes / 120 frames)
cmp out.p010 ref.p010         # identical (20,736,000 bytes / 30 frames)
```

Both are **identical**. That proves decoding, libswscale's plane rearrangement
and the tightly packed stride calculation are all exact: not "looks right" but
bit-identical.

### WP5-C: VAAPI hardware decoding (passed, no device needed)

The same `LinuxFFmpegVideoDecoder` tries VAAPI when `DecoderPreference` is not
`SoftwareCompatible`, and decodes in software otherwise.

**Every failure path falls back to software instead of throwing**: on Linux, no
render node or a driver that does not implement the codec are normal states, not
reasons to refuse decoding. `decoder_acceleration()` and
`selected_decoder_is_hardware()` report **what was actually obtained**: if the
`get_format` callback finds libavcodec did not offer `AV_PIX_FMT_VAAPI`, it
switches the state back to `Software` rather than falsely reporting hardware.

Capability detection asks the codec itself (`avcodec_get_hw_config` +
`AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX`) rather than guessing: the build may
not include the hwaccel at all, even if the platform has a render node.

VAAPI frames live in video memory, so `av_hwframe_transfer_data` downloads them
before the packing conversion, followed by an `av_frame_copy_props`: the
transfer moves pixels but not metadata, and color merging reads those fields.

#### Acceptance: **bit-identical** to software decoding

```
=== software ===
decoder : h264 (libavcodec software, slice-threaded) output=nv12 hardware=no
frames  : 120        first frame : 1170x2532 stride=1170 bytes=4443660

=== hardware (vaapi) ===
decoder : h264 (libavcodec vaapi) output=nv12 hardware=yes
frames  : 120        first frame : 1170x2532 stride=1170 bytes=4443660
```

```sh
cmp sw.nv12 hw.nv12   # identical (533,239,200 bytes / 120 frames)
```

H.264 decoding is bit-exact by specification, so "identical" is the result that
**should** appear; it also verifies that the hwframe download path, the metadata
fix-up and the packing conversion add no error. It means WP5-A's byte-for-byte
comparison with `ffmpeg -pix_fmt nv12` holds for the hardware path too.

(Later, with FFmpeg 6.1, swscale's NV12→NV12 path turned out to zero the chroma
plane, which gave a green picture on VAAPI; same-format frames are now copied
row by row instead of going through swscale.)

#### Not done yet
- HEVC uses the same code, but the acceptance material is High 10 H.264: the
  probe only parses `avcC`, and HEVC parameter sets in MP4 live in `hvcC`, so
  testing HEVC needs `hvcC` parsing in the probe first.

### WP5-B: PipeWire audio renderer (passed, no device needed)

`src/Core/src/Audio/LinuxPipeWireAudioRenderer.{h,cpp}` implements
`IAudioRenderer`.

**The queue decisions are not rewritten**: capacity, the startup / high-water
thresholds and the drop plan all come from `Audio/PcmBufferPolicy.h`, extracted
in WP1 precisely so that both platforms judge "late packets" and "oversized
packets" the same way. The only local parts of this file are the ring buffer's
memcpy mechanics and the PipeWire pipeline.

Gain is deliberately aligned too: the same 1/10000 units and the same linear
ramp within one output buffer, so volume changes and muting sound the same on
both platforms, without clicks. It does **not** use the session manager's
volume control, which would make playback depend on which manager is
installed.

Only one format is offered: `checked_wasapi_buffer_layout` already limits the
acceptable set to interleaved signed PCM16, i.e. `SPA_AUDIO_FORMAT_S16_LE`;
there is nothing else to negotiate.

#### Acceptance: `src/Core/tools/LinuxAudioProbe.cpp`

Pushes a 440 Hz sine in real time at the device's packet size (512 frames) and
reads back the counters. The criterion is that `rendered_frames` grows while
underruns stay at 0, which can only happen if the PipeWire graph really pulls
data from this renderer's ring, so one run covers the connection, format
negotiation and the process callback.

```
format                : 44100 Hz 2 ch s16le packet=512 frames
while streaming       : active=yes queued=3303 rendered=127976 dropped=1329 underruns=0   ← 3 s
while streaming       : active=yes queued=3482 rendered=349064 dropped=734  underruns=0   ← 8 s
```

**`dropped` is not a defect, and this was verified**: the 8-second run pushed
2.7 times as much audio as the 3-second one, yet dropped less (734 < 1329).
Drops not growing with duration means they all happen at startup: during the
few tens of milliseconds while PipeWire negotiates the stream, `process` has
not been called yet, the ring fills past high-water (4096 frames), and the
shared policy drops the backlog by design rather than carrying the latency
forever. After that the steady state has 0 drops and 0 underruns, with the
queue stable at 3.3–3.5 k frames (about 75–79 ms).

#### One known difference from WASAPI

On WASAPI, construction fails when no output endpoint is available, and the
capture session turns audio off accordingly. PipeWire's `pw_stream_connect` is
asynchronous: with no daemon it still returns success and later moves to
`PW_STREAM_STATE_ERROR`. So the constructor does **not** wait here, which would
need an arbitrary timeout constant. The error state is logged, and
`stats().active` is the real signal for upper layers. This is a difference, not
an equivalent implementation.

#### An option left for Xingyi to decide

The ring buffer's memcpy mechanics now exist once in each of the WASAPI and
PipeWire files (about 15 lines each; all *decision* logic is already shared).
Removing the duplication entirely would mean extracting the ring itself from
`WasapiRenderer`, which is not "interface extraction" but moving state: a
structural change to an upstream file that would need Windows CI to recheck.
**It was not done unasked.** The current amount of duplication is acceptable.

### WP5-D step one: libplacebo preview renderer (passed, no device or window needed)

`src/Core/src/Media/LinuxPlaceboRenderer.{h,cpp}`: turns a `DecodedFrame` into
display-ready RGBA, the half that replaces the Windows D3D11 preview.

**Step one deliberately stops at "rendered, and the host can read it back".**
Exporting the image as a dmabuf with Vulkan semaphores for Avalonia to import is
step two, and it belongs to the window that imports it (WP6). Keeping them
apart means the color pipeline can be verified **on its own**, with no window
and no device.

Frames are tightly packed semi-planar buffers, so each plane is uploaded as a
texture and described to libplacebo with `pl_frame`'s plane/component model.
The color description comes straight from the frame instead of letting
libplacebo guess; that is why `VideoColorDescription` is carried all the way
here: **the same metadata drives both the GPU path here and the CPU path in
`VideoFrameCopy.cpp`**, so each can check the other.

P010's 10 significant bits sit at the top of each 16-bit word, so libplacebo is
told explicitly `sample_depth=16, color_depth=10, bit_shift=6`; otherwise it
would treat it as a 16-bit signal. Scaling uses `pl_rect2df_aspect_copy` to
letterbox rather than stretch: the phone's aspect ratio is the point.

#### Acceptance: agreeing with two independent references

`src/Core/tools/LinuxRenderProbe.cpp` reads one raw NV12 frame (**the input is
exactly `LinuxDecodeProbe`'s output, which is already byte-identical to
ffmpeg**, so this tool really tests the GPU color pipeline, not the decoder),
renders it, reads it back, and compares it pixel by pixel with this project's
own `convert_yuv_to_sdr`:

```
device                : NVIDIA GeForce RTX 4060 Laptop GPU
target                : 1170x2532
vs CPU colour maths   : mean=0.873 worst=163 at (1147,1256)
verdict               : PASS
```

And independently against ffmpeg's RGB conversion (on a sampling grid):
`mean=0.953 worst=91`.

**A large `worst` with a `mean` below one channel step is exactly what 4:2:0
should look like**: libplacebo interpolates chroma while the CPU reference uses
co-sited samples, so hard color edges inevitably differ a lot while flat areas
nearly match. The criterion is mean ≤ 1 channel step, because exceeding it would
mean the two sides understand the color description differently, not just
interpolate differently.

The output PPM was checked by eye: `testsrc2`'s color bars are in the right
order (red/green/yellow/blue/magenta/cyan), the diagonal sweep is continuous
without tearing, the timecode is at the top left (no vertical mirroring like in
S3), and the 1170×2532 portrait proportions are right.

#### Step two: exported memory FD and two-way semaphores (passed)

`ExportedSurface` provides everything an external Vulkan importer needs: the
memory FD, **two** semaphore FDs, the `VkFormat`, and the allocation size and
offset. The renderer keeps ownership of the FDs and they live as long as it
does; an importer that needs them longer `dup()`s them itself.

**Semaphores in both directions are the key**, not just one:
`render_completed` is signaled by the renderer, and the importer waits for it
before sampling; `available` is signaled by the importer, and the renderer waits
for it before touching the image again. Without either one, the importer would
sample a half-drawn image.

When the platform cannot export (`export_caps.tex/sync` lacks `PL_HANDLE_FD`),
it is **not treated as fatal**: `exported_surface().valid == false`, and the
read-back path works as usual. Honest reporting is more useful than pretending
to succeed.

Measured on this machine:

```
exported surface      : memory_fd=65 done_fd=66 free_fd=67 vk_format=37 size=12124160 offset=0
vs CPU colour maths   : mean=0.873 worst=163 at (1147,1256)
verdict               : PASS
```

`vk_format=37` is `VK_FORMAT_R8G8B8A8_UNORM`; the allocation of 12,124,160 bytes
is larger than 1170×2532×4 = 11,849,760, the normal result of row pitch/tiling
alignment.

**And with export added, the read-back result is byte-identical to the previous
run**: exporting did not disturb the rendering path. That is the strongest
verification available at this step; actually importing the FD into a window is
WP6's job.

CI only **builds** it without running it: hosted runners have no usable GPU,
and `make_placebo_preview_renderer` throws in that case rather than pretending
to succeed.

### WP6 step one: preview C ABI (passed, no device needed)

`src/Core/include/iPhoneMirror/LinuxPreviewApi.h` + `src/Core/src/LinuxPreviewApi.cpp`.

**Why a new header instead of adding to `CoreApi.h`.** The preview API in the
shared header is HWND-shaped (`im_attach_preview_window(void* hwnd)`), and that
shape has no honest implementation on Linux: the model decided in D1 hands the
window **an exported Vulkan image**, not a native handle for it to draw into.
Together with the rule that "Linux backends are always new files", this leaves
the shared header's `ApiVersion` and existing interface untouched.

Five exports: `im_linux_preview_abi_size` / `_open` / `_close` / `_describe` /
`_present_nv12`. **The self-checked size comes from the S3 lesson**: there the
managed struct was 144 bytes smaller than the native one and `pms_describe`
silently wrote out of bounds. Now the managed side compares `abi_size` at
startup and exits with a clear error on a mismatch instead of corrupting
memory.

`im_linux_preview_present_nv12` exists so this layer could be verified before
the capture session was connected to the renderer; the real streaming path goes
straight to the renderer and does not use this call.

#### Acceptance: through the exported symbols, not the C++ interface

`src/Core/tools/LinuxPreviewAbiProbe.cpp` includes only that header, links only
`iPhoneMirror.Core`, and calls the exported C entry points: an ABI can be wrong
where the C++ interface is fine, so it has to be tested this way. It is fed
**the frame captured from the real device** (the raw NV12 written by
`LinuxDecodeProbe`):

```
abi size              : library=48 caller=48 match
surface               : valid=1 2360x1640 vk_format=37
descriptors           : memory=65 done=66 free=67
allocation            : size=15761408 offset=0
present               : ok (0)
verdict               : PASS
```

`nm -D` confirms all five symbols are exported with default visibility.

### WP6 step two: minimal Avalonia shell (import works, picture not yet on screen)

`src/LinuxShell/`: a standalone Avalonia 12.1.1 project, not in `build.ps1` and
with no solution entry, so the Windows build is unaffected. It P/Invokes those
five exports and imports with `ICompositionGpuInterop`. (This prototype was
later superseded by the Qt app in `src/LinuxApp`.)

#### A real multi-GPU bug fixed

The first run threw `PlatformGraphicsContextLostException` in
`ServerCompositionDrawingSurface.PerformSanityChecks`: **the import succeeded
and the first present failed**.

The cause was a **device mismatch**: libplacebo in Core picks its own Vulkan
device (NVIDIA on this machine) while the compositor uses another. **An image
exported by one physical device cannot be imported by a compositor running on
another**, and that error is only reported at present, not at import.

The fix passes the compositor's device UUID all the way down:
`im_linux_preview_open` gained a `const std::uint8_t* device_uuid` parameter →
`pl_vulkan_params.device_uuid`. The managed side takes it from
`_interop.DeviceUuid`. The S3 spike did this originally (`has_device_uuid` +
`device_uuid[16]`); it was lost in the move to Core.

After the change the window's self-diagnosis reads:

```
abi size: match
compositor device uuid: 8680A8A704000000000020000000000...
surface: 2360x1640 vk_format=37 size=15761408
import image and semaphores: ok
```

**The import works**, and `PlatformGraphicsContextLostException` no longer
appears.

#### But the picture was still black; this step was not done

The window was black and the status text stayed at
`import image and semaphores: ok` instead of becoming `presented N frames`.
Running with `--frames 30` hung without exiting (killed by `timeout` with 124),
meaning **not a single present completed**.

#### Diagnostics located it: Core never signaled `render_completed`

Each early return in `PresentAsync` got its own diagnostic string,
`UpdateWithSemaphoresAsync` was wrapped in try/catch, and the status was also
printed to stdout (**the composition visual covers the window as soon as it
presents, so the on-screen line becomes unreadable exactly when there is
something to report**).

stdout then showed only the four initialization lines and **nothing after**:
no `presented N frames`, no `present skipped: ...`, no exception. Control flow
entered `PresentAsync` but **never came back from
`await UpdateWithSemaphoresAsync`**, which also explains the hang with
`--frames`.

The cause was **a semaphore deadlock, with the gap on our side**: the
compositor waits for `render_completed` to be signaled before sampling, and
Core's `present()` only did `pl_render_image` and **never signaled that
semaphore**.

The S3 spike did it like this (`PlaceboSurfaceShim.c:626-636`): after rendering,
`pl_vulkan_hold_ex` with `hold_params.semaphore.sem` set to `render_completed`:
**the hold is what hands the image over and signals**; at the start of the next
frame `pl_vulkan_release_ex` (waiting on `available`) takes it back. When I moved
export into Core I moved only "create and export the semaphores" and missed
"drive them with hold/release".

So WP5-D2's statement that "with export added, read-back is byte-identical and
the rendering path is undisturbed" was correct but **incomplete**: the read-back
path does not need hold/release, the import path does. **Verifying only
read-back cannot catch this gap.**

Next step at the time: add `pl_vulkan_hold_ex` (signal = `render_completed`) at
the end of `present()` and `pl_vulkan_release_ex` (wait = `available`) at the
start of the next `present()`, and make `read_back_rgba` release first while
held, or read-back would fight the compositor for the image.

#### With hold/release, the picture reached the screen

`present()` now: at the start `pl_vulkan_release_ex` (waiting on `available`)
takes the image back → render → `pl_vulkan_hold_ex` (signal =
`render_completed`) hands it over. `read_back_rgba` also releases first, or
read-back would fight the importer for the same image. The shared layout is
`VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL` with queue family
`VK_QUEUE_FAMILY_IGNORED`, matching the S3 spike.

```
abi size: match
compositor device uuid: 8680A8A7040000000002000000000000
surface: 2360x1640 vk_format=37 size=15761408
import image and semaphores: ok
presented 1 / 2 / 3 / 60 frames of 2360x1640
```

**Animation was checked too**: with `testsrc2` material that has obvious motion
(a diagonal sweep + frame number), two screenshots 4 seconds apart differ, and
the frame count reached 360 (the 120-frame material loops). In the window the
diagonal line moves and the overlaid `presented 299 frames of 1170x2532` keeps
changing. The read-back path is unaffected; `RenderProbe` and
`PreviewAbiProbe` still PASS.

#### This step plays a file, not a device, so using the iPad does not change the picture

At this point `src/LinuxShell` was fed from a raw NV12 file and **not connected
to a device at all**. Xingyi seeing "it moves, but what moves is not the iPad's
live screen" was by design: this step was meant to prove that "an image
rendered by Core can be bound to a window and shown", and decoupling it from USB
capture makes that verifiable without a device.

(The "frozen" look the first time had another reason as well: what was playing
then was 300 frames of the iPad home screen captured from the device, and that
home screen was itself static, so it naturally looked like a single frame.)

#### Done: `im_start_capture` lives up to its name; the real device's picture is in the window

`LinuxCoreApi.cpp` now really constructs the shared `CaptureSession` and calls
`start(false)` (`use_usbdk` is always false: UsbDk is a Windows backend, and
Linux only ever picks LibUsb1); `im_stop_capture` stops it,
`im_get_capture_status` maps `Snapshot` to `CaptureStatus` field by field, and
`im_get_latest_video_timestamp` reports real timestamps.
`im_start_capture_with_options` still returns not implemented, but the reason
became "option mapping not done (P5b)" instead of "capture not done": starting a
session while silently dropping half the options is exactly the kind of false
success this file refuses to report.

The preview side gained `im_linux_preview_present_latest()`: it takes the
newest frame from `CaptureSession::next_render_frame()`'s mailbox and calls
`present()` directly. It crosses translation units through
`LinuxCaptureBridge.h`, **returning a frame rather than a session pointer**: the
session pointer is only valid while the lock is held, and handing out a raw
pointer is waiting for a concurrent `im_stop_capture` to turn into a
use-after-free. With no frame it returns `DeviceNotFound` rather than an error:
the handshake and the first key frame take time, and a caller polling on a timer
would otherwise log a failure on every tick.

Measured (`src/LinuxShell --device <udid>`):

```
capturing 00008122-000161993C98401C…
waiting for the first frame (125 polls)
waiting for the first frame (250 polls)
presented 1 / 2 / 3 / 60 / … / 5340 frames from 00008122-000161993C98401C
```

Meanwhile the device was at `numcfg=5 active=5`: `CaptureSession` sent 0x52
itself and the Valeria-aware usbmuxd chose configuration 5 itself. **Xingyi
confirmed the window showed the iPad's live screen.**

#### Two bugs this step exposed

**One: encoding 32-bit `wchar_t` on the managed side.** The first run reported
`im_start_capture_ex returned -7: l`: the error message was a single character.
D2 decided to keep `wchar_t` on Linux, where `wchar_t` is **32 bits**, while
.NET marshals wide strings as UTF-16, so `libusb…` was read as `l` and cut off,
and **the serial passed in was likewise down to one character**, so the device
was not found. The new `Interop/NativeWide.cs` marshals both directions by hand
with `Encoding.UTF32`. **This is an unavoidable consequence of D2 at the managed
boundary; it had not shown up because no caller had crossed that boundary
before.**

**Two: upside down.** Xingyi saw at a glance that the picture was upside down.
Avalonia's importer samples Y in the opposite direction from libplacebo; the S3
spike solved this with `pl_swapchain_frame.flipped = true`. We do not use a
swapchain, so the equivalent is to swap the target crop's top and bottom
(`y0 > y1` tells libplacebo to flip). **But that flips the read-back path too**,
and `RenderProbe` compares it with a top-down CPU reference, so
`read_back_rgba` reverses the row order back. After the change `RenderProbe` is
still `mean=0.873`, exactly as before the flip, showing the two cancel out
precisely.

#### Notes on the forwarding seam (for later reference)

It was thought that all that remained was forwarding decoded frames to the
renderer. After looking, that judgment needed correcting.

**The forwarding seam already exists**: `CaptureSession::next_render_frame()`
returns an immutable latest-frame mailbox
(`std::shared_ptr<const media::DecodedFrame>`), and its comment says "every
preview window reads the same mailbox; a destructive FIFO here would give
multi-window renderers stale GPU references". So the preview side only has to
poll it and `present()` each new frame; no new distribution mechanism is needed.

**But at the time there was no live session to poll on Linux**:
`im_start_capture` / `im_start_capture_ex` in `LinuxCoreApi.cpp` still returned
`not_implemented(L"wired mirroring", L"WP4/WP5")`, and the headless tool
**drove `SessionProtocol` directly** without going through `CaptureSession`.

So the real content of M1's last task was: **assemble the four pieces already
verified separately (USB claim, the `SessionProtocol` handshake, the FFmpeg
decoder, the libplacebo renderer) into a real session on Linux, so that
`im_start_capture` lives up to its name**, then poll `next_render_frame()` from
the preview side. That is bigger than "add one forwarding call", but every
piece's behavior had been verified on a real device or offline, so it was
assembly, not exploration.

`im_linux_preview_present_nv12` was the interim entry point before this step;
once assembled, the streaming path goes straight to the renderer and no longer
needs it.

### Polish items and the state of reverse control

#### The environment report now explains the usbmuxd requirement


`LinuxEnvironmentProbe`'s `Report` gained `ValeriaMuxSupport` (`Unknown` /
`Verified` / `Rejected`), and `describe()` reports on it. This carries out the
decision to "**detect and report, do not replace the user's daemon**", based on
the sentence in `IPhoneFilterDriverService.cs`:
"The WPF process intentionally never installs or mutates drivers."

**It is judged by observation, not by asking**: usbmuxd's socket protocol does
not report a version, so only one situation gives a definite answer: seeing a
device in the capture configuration **while usbmuxd is still connected to it**
proves coexistence, and the opposite (configuration present, usbmuxd not
connected) disproves it. The automatic `Verified` / `Rejected` judgment is not
wired up yet (`probe()` does not enumerate configuration counts), so the actual
output takes the `Unknown` branch and states the **requirement** clearly:

```
Wired capture needs a usbmuxd that supports the Valeria configuration (1.1.1 does not); no conclusive evidence has been observed yet.
```

Wiring up the automatic judgment needs `probe()` to read both libusb's
configuration count and usbmux's `ListDevices` and correlate them;
`LinuxDeviceManager` already does that merge, so the data sources exist.

#### "Drain at startup" measured: the normal path does not need it; the problem only follows an abnormal exit

Two `--device` runs back to back: the first produced only 1 frame, the second
1200. Before the first there had been an instance killed with `pkill`, which
gives `im_stop_capture` no chance to run, so the next start needs extra time to
clean up. **Back-to-back sessions after a normal `im_stop_capture` do not have
this problem**, so it is not a defect of the normal path but "device state needs
recovering after the process is killed". If anything is done, it is recovery
after a crash or kill, not a drain on every start.

#### Reverse control feasibility probe: the BlueZ route works (both checks passed)

The survey could only answer "are the capability bits there", not "will BlueZ
let us register an HID service": its built-in `input` plugin handles the HID
**host** role, and historically it has refused `GattManager1` registrations for
some SIG-reserved UUIDs. So two minimal probes were written to test it
(`/tmp/hogp_probe.py`, `/tmp/adv_probe.py`: read-only plus register and
immediately unregister, changing no configuration):

```
RegisterApplication(00001812-0000-1000-8000-00805f9b34fb): ACCEPTED
RegisterAdvertisement(peripheral, appearance=mouse):       ACCEPTED
UnregisterAdvertisement: ok
```

The environment's capability bits are all there too:

| Item | Measured |
|---|---|
| BlueZ | 5.87, `bluetooth.service` active |
| Adapter | `hci0`, with both `org.bluez.GattManager1` and `org.bluez.LEAdvertisingManager1` |
| Controller supported settings | Include `le` and `advertising` (i.e. the peripheral role is supported) |
| Advertising instances | `SupportedInstances=12`, 0 in use |
| Managed-side dependencies | `python-dbus 1.4.0` + PyGObject available; BlueZ also ships `btgatt-server`/`gatt-service` for comparison |

**Conclusion: reverse control through BlueZ HOGP is feasible and needs no
redesign.** This was the first thing to confirm before starting, and it is
confirmed.

`Appearance` is `0x03C2` (Mouse), not an arbitrary value: iOS filters the HID
peripherals it is willing to pair by appearance, so the field is not
decoration.

The remaining unknowns were no longer "can it be done" but "how does iOS react":
whether AssistiveTouch has to be turned on by hand on the iPad, how coordinates
and rotation map (the 68 lines of `BluetoothMouseOrientationMapper` exist for
exactly this), and whether pairing needs user interaction. These are
real-device gates, needing Xingyi to pair once.

#### The reverse control base runs (BlueZ HOGP, no iPad needed)

Four files under `src/LinuxShell/Services/`:

- `BluezInterfaces.cs` / `GattObject.cs` / `GattNodes.cs`: the D-Bus objects
  BlueZ expects a GATT application to **export**. **BlueZ's model is the
  reverse of WinRT's**: in WinRT you ask a provider to create characteristics
  for you; in BlueZ you export objects and it walks them itself.
- `BluezHidService.cs`: registers the HID service (0x1812) + Report Map + HID
  Information + HID Control Point + four Reports (each with a Report Reference
  descriptor), then registers a peripheral advertisement.
- `HidReportMap.cs`: the report descriptor.

Measured (`--hid-probe`, no iPad needed):

```
bluez hid register : ok
diagnostic         : advertising as "iPhoneMirror Linux" on /org/bluez/hci0
```

And checked from BlueZ's side, not just from our own return values:

```
while running   ActiveInstances: 1
after teardown  ActiveInstances: 0
```

**Note that this is not the same as the two Python probes**: the probes asked
"will BlueZ accept **any** such application"; this step asks "is **our own**
D-Bus object tree right".

##### Two pitfalls hit

**Tmds.DBus requires D-Bus interfaces to be `public`.** They were first
declared `internal`, and at run time it reported
`TypeAccessException: ... GattServiceNodeAdapter.StartWatchingSignals() to access
type IGattService1 failed`: it generates adapters in a dynamic assembly, which
cannot reach `internal` types.

**`Tmds.DBus 0.21.2` has a known high-severity vulnerability**
(GHSA-xrw6-gwf8-vvr9), and NuGet audit turns it straight into a build error
(this project has `TreatWarningsAsErrors` on). Switching to the current `0.95.1`
is clean.

##### Where reuse ends and duplication begins

The five pure C# files with **zero `using`s** are **compiled by link, not
copied**, with `<Compile Include="../App/Services/...">`, so the two platforms
cannot drift apart. `BluetoothClientInfo.cs` is deliberately not linked: it
references the WPF project's localization.

`HidReportMap.Descriptor` is a **copy** of `BluetoothHidMouseService.ReportMap`;
this one is duplicated rather than linked, for the reason given in the file
header: the WPF project does not build on Linux, and extracting it would mean
**changing a file this side cannot build to verify**. That extraction should be
a separate change verified by Windows CI.

##### Real device: iOS accepted the descriptors and subscribed to all four reports

Xingyi paired the iPad successfully. On BlueZ's side:

```
dev_77_D2_EB_76_9A_75  name="iPad (3)"  paired=true  connected=true
```

And **the decisive criterion is not pairing but subscription**: pairing only
shows iOS recognized the device; subscription shows it parsed our report map and
enabled notifications:

```
report 1: subscribed — iOS has attached to the HID service   ← keyboard
report 2: subscribed                                          ← mouse
report 4: subscribed                                          ← consumer
report 5: subscribed                                          ← navigation
```

**All four input reports were subscribed**, so iOS accepted the whole report
descriptor, not just part of it.

Then real reports were sent (`--hid-test`, the mouse drawing a square):

```
subscribed — moving the pointer in a square
done: 800 mouse reports sent
```

HOGP report values **do not contain the report ID**: the ID is carried by the
Report Reference descriptor, so the mouse payload is 6 bytes: buttons, X
(signed 16-bit), Y, wheel. Get this wrong and iOS silently drops the reports.

##### Reverse control works: the pointer moves on the iPad

Xingyi confirmed the pointer moves. **Two things took it from "subscribed but
nothing happens" to "really moves", both found by comparing against the Windows
implementation**, not guessed:

**One: the Protocol Mode characteristic (0x2A4E) was missing.**
`BluetoothHidMouseService` has `DefaultProtocolMode = [0x01]` (Report mode) and
publishes it as a readable and writable characteristic. We did not have it: iOS
subscribed to the reports, but **had nothing to read to determine whether those
reports were boot mode or report mode**, so the reports meant nothing.

**Two: encryption flags on the report characteristics.** The Windows side sets
`GattProtectionLevel.EncryptionRequired` on both the report map and the reports.
We had used plain `read` / `notify`; BlueZ's equivalents are `encrypt-read` /
`encrypt-notify`. **iOS subscribes even without the encryption flags but
produces no pointer from them**: the easiest place to misjudge it as "connected
fine but the protocol is wrong".

A self-inflicted pitfall along the way: Protocol Mode was first put at `char6`,
colliding with the four reports at `char3..char6`, and `RegisterObjectAsync`
threw `An item with the same key has already been added`. Moved to `char7`.

And a lesson about "how to check": the first version moved the pointer around a
small 24-unit square, 20 times, **finishing in about 20 seconds**; by the time
Xingyi looked it was long over, giving a false negative. It only became visible
with 60-unit steps sweeping for a set number of seconds. **How long a check can
be observed is part of its design too.**

##### The preview window's mouse and keyboard are wired to HID reports

`Services/HidInputBridge.cs`: Avalonia pointer/key events → HID reports.

**Mouse reports are relative, not absolute coordinates**: the descriptor marks
X/Y as `0x81, 0x06` (Data|Variable|Relative), so deltas are sent, and the
pointer's position on the device never needs to be known. Conversely, sending
absolute coordinates taken from the window would be wrong: iOS moves the cursor
itself.

Direction mapping goes through `BluetoothMouseOrientationMapper`, **the same
file Windows uses** (compiled by link, not a copy), so a rotated preview behaves
the same on both platforms.

The keyboard sends HID usage IDs rather than scan codes, and **only maps the
keys mirroring actually needs**: an unmapped key sends nothing rather than a
possibly wrong usage; sending the wrong thing is worse than sending nothing.

Reverse control is only attached in `--device` mode. When playing a file it is
not: that would let a window showing something else operate the real device,
which invites accidental input.

Capture and reverse control run together (in one process, USB and Bluetooth do
not interfere):

```
capturing 00008122-000161993C98401C…
reverse control : ready
presented 120 frames from 00008122-000161993C98401C
ActiveInstances: 1
```

A self-inflicted bug fixed along the way: `AttachReverseControl` was hooked up
twice (one replacement matched two places while editing), which started two
`BluezHidService`s, two advertisements, and sent every action's reports twice.

##### The real cause of the frozen picture: the D-Bus connection captured the UI thread

With capture and reverse control both on, the picture froze after a few frames.
My first judgment was "every `PointerMoved` synchronously sends a D-Bus signal,
pointer events arrive hundreds of times a second, and the UI thread is
saturated", so reports were moved to **a dedicated thread with coalescing**
(using the Windows `BluetoothMouseReportCoalescer`, which had been linked in
but not used).

That change was right in itself and worth doing, but **it was not the cause of
the freeze**: after it, with **the mouse not touched at all**, the picture still
stopped after frame 3.

The real cause is that `Tmds.DBus` **captures the synchronization context in
which the connection is established**. `hid.StartAsync(...)` was started from
Avalonia's UI thread, so **every incoming BlueZ call** (every characteristic
read, every notification bookkeeping step) was queued back onto the UI thread.
The timer presenting frames was starved.

The fix puts it inside `Task.Run`: thread-pool threads have no synchronization
context, so D-Bus work stays off the UI thread. Afterwards 780 frames in a row
advanced steadily with reverse control online.

**A methodological point worth recording**: the first explanation (the UI
thread saturated by pointer events) sounded reasonable and did explain the
symptom, so I reported "fixed" after the change. But **I did not check the
counterexample "it also freezes without touching the mouse"**, which takes ten
seconds to try and would have overturned that explanation at once. A plausible
explanation is not the same as a correct one.

##### Still not fixed: with reverse control on, the picture freezes after a few hundred frames

The synchronization context fix **really helped but was incomplete**: the freeze
moved from frame 3 to around frame 800 (Xingyi measured a stop at 821). The
process is alive, in state `Sl`, about 11% CPU, 28 threads: **blocked, not
spinning**.

Having given two "plausible but wrong" explanations in a row by then, I did not
guess a third. **Established facts**:

- Capture alone is stable (5340 frames in a row without trouble earlier).
- Capture + reverse control together freeze; the synchronization context fix
  moved the freeze from 3 frames to about 800.
- When frozen the process is blocked, not burning CPU.
- This time it was related to mouse interaction (Xingyi was trying the mouse at
  the time).

**Not established**: what exactly blocks.

**The architecturally right next step is `AcquireNotify`** (BlueZ ≥ 5.46): it
returns a file descriptor that reports are written to directly, **removing D-Bus
signals from every report's hot path entirely**. Sending PropertiesChanged
signals at hundreds of reports a second is the wrong mechanism anyway: **whether
or not it causes the freeze, this step should be done**. The implementation used
PropertiesChanged first because it is the most direct path in BlueZ's
documentation.

Until then reverse control became **opt-in** (`IPHONEMIRROR_REVERSE_CONTROL=1`),
off by default. The reason is simple: mirroring itself is stable, while hooking
up input freezes the picture after a few hundred frames, so **turning it on by
default would trade a working feature for a broken one**.

(The Qt app's `BluetoothControl` keeps all D-Bus work in the main thread's event
loop and coalesces motion on an 8 ms timer, and has not shown this freeze in
testing so far.)

##### A lesson about test scaffolding

Several "the command printed nothing and the log file does not exist" episodes
were my own doing: a compound command started with
`pkill -f iPhoneMirror.LinuxShell`, and **`pkill -f` matches its own command
line**, so it killed the shell running the whole compound command. While
investigating I nearly concluded the program had failed to start.

##### What remains are real-device gates

`Appearance` is `0x03C1` (Keyboard). The feature report (id 3) is **deliberately
not exported**: no code writes it yet, and exporting a characteristic that is
never written is a promise not kept.

The next step needed Xingyi's help: **pair this machine once in the iPad's
Bluetooth settings**, and only then can it be verified whether iOS accepts this
HID peripheral, whether AssistiveTouch needs turning on by hand, and how
coordinates and rotation map.

#### Reverse control (controlling the iPad from the desktop): status and shape


The Windows implementation is `src/App/Services/BluetoothHidMouseService.cs`,
**1515 lines of WinRT GATT**: the desktop registers itself as a BLE HID
peripheral (GATT server), and the iPad treats it as a Bluetooth mouse/keyboard.
Around it are a few **pure C#, platform-neutral** pieces that can be reused as
they are:

| File | Lines | Nature |
|---|---|---|
| `BluetoothHidMouseService.cs` | 1515 | **WinRT; needs a Linux counterpart** |
| `BluetoothClientRouteTable.cs` | 165 | Pure C#, reusable |
| `BluetoothMouseOrientationMapper.cs` | 68 | Pure C#, reusable |
| `BluetoothMouseReportCoalescer.cs` | 32 | Pure C#, reusable |
| `BluetoothClientInfo.cs` | 22 | Pure C#, reusable |
| `BluetoothControlNoticePolicy.cs` | 18 | Pure C#, reusable |
| `BluetoothHidProtocol.cs` | 7 | Pure C#, reusable |

That is, **about 285 lines can move straight over, and 1515 need a new
foundation**. The Linux counterpart is BlueZ's `org.bluez.GattManager1` + HOGP
(HID over GATT) over D-Bus, quite a different shape from WinRT's
`GattServiceProvider`. It also needs Bluetooth pairing with the iPad, a
real-device gate.

**Note that this conflicted with the recorded v1 scope**: the "v1 explicitly
excludes" section said "BLE HID mouse/keyboard control: WinRT GATT → BlueZ D-Bus
HOGP is a separate module, to be scheduled after verifying iOS AssistiveTouch
behavior on a real device". Xingyi then scheduled it as the next task after M1,
so that entry needed updating to the new priority; **a scope change is Xingyi's
to confirm, not mine to make**, so the conflict was only recorded here.

### P5b frontend port: survey and phases (measured, not started)

`src/App` totals **35,636 lines** (`.cs` + `.xaml`). Split by whether it can be
used directly:

| Category | Count | Handling |
|---|---|---|
| Platform-neutral `.cs` (no `using System.Windows` / `using Windows.`) | 48 files, **9,538 lines** | **Compile by link, do not copy** |
| `.cs` depending on WPF / WinRT | **34 files** | Need Avalonia counterparts |
| XAML windows | **17** + `MainWindow.xaml` | Need rewriting |

The neutral files are favorably distributed: **37 in `Services/`**, 6 in
`Updater/`, 3 in `Models/`. That is, **the business logic is largely neutral and
the Windows dependencies are concentrated in the UI layer**, consistent with the
Bluetooth files (those 5 zero-`using` files are already compiled by link).

One constraint to know in advance: `iPhoneMirror.App.csproj` depends on
**`WPF-UI 4.3.0`** (a Fluent-style WPF control library), and **Avalonia has no
equivalent**. So the 17 windows will not pass with "change the XAML namespace";
colors, control appearance and window decoration all need redoing. That is the
real cost of this port, not the 34 `.cs` files.

#### Phases

1. **Link in the 48 neutral files and get them compiling.** This immediately
   exposes files that "claim to be neutral but are not" (like
   `BluetoothClientInfo.cs`, which references localization); low cost, and it
   nails down the shared foundation.
2. **Localization.** `Localization/` is 3 `.xaml` resource dictionaries + 1
   `.cs`, 2,386 lines. Avalonia looks up resources differently, and every window
   depends on this, so it comes first.
3. **Main window.** Device list, preview, status; a working preview control
   already exists, on the same C ABI.
4. **The 17 child windows**, ordered by user path rather than alphabetically:
   settings > notifications > developer tools.
5. **Reverse control regression** (Xingyi put it after the frontend):
   `AcquireNotify` takes D-Bus signals off the report hot path.

#### Why survey before starting

A 35k-line port explored while writing would keep reworking "can this file be
used directly or not". **Measuring the three numbers 48/34/17 first gives the
phases a basis**, especially the lack of a `WPF-UI` equivalent: discovering
that two days in would have meant throwing away every window written on the
"change the namespace" assumption.

(This plan was not carried out. The Linux GUI became a smaller Qt Quick app
instead; see the next section.)

### v1 explicitly excludes

- The virtual camera (`src/VirtualCamera`): on Linux it should use v4l2loopback
  or a PipeWire virtual node, keeping the shape of `VirtualCameraApi.h`;
  implementation deferred.
- ~~BLE HID mouse/keyboard control~~ → **moved into scope by Xingyi**
  (2026-09-05: "finish this, do reverse control, then port the original
  frontend"). Feasibility verified; see "Reverse control feasibility probe". It
  shipped in the Qt app.
- The in-app overwriting updater: on Linux this is left to package managers (or
  to downloading a new portable build); only "check and notify" would be kept.

### Qt app and later work

The Avalonia frontend port was replaced by a Qt Quick app, `src/LinuxApp`
(binary `iphonemirror`), that uses Core's Linux C ABI directly. What it adds,
roughly in order:

- **Qt app and control** (from the `linux-qt-control` branch): a single mirror
  window that follows the device's rotation, renders through the exported
  Vulkan image with libplacebo, and plays audio through PipeWire. Control goes
  through the pymobiledevice3-based bridge in `tools/bridge` and needs iOS 17.4
  or later with Developer Mode; `scripts/linux/setup-control.sh` installs its
  Python environment with uv.
- **Wi-Fi mirroring** over the device's developer connection (iOS 27 or later),
  with a separate decoder built from patched FFmpeg 8.1.2
  (`scripts/linux/setup-wireless.sh`), because the device changes its encoded
  resolution mid-stream. This replaced the planned UxPlay route.
- **Ubuntu 24.04 support**: builds with Qt 6.4, FFmpeg 6.1 and libplacebo 6;
  the Vulkan handoff between Core and the Qt window is synchronized on the host
  where the older libraries lack the needed calls; Vulkan Video is skipped on
  devices without a decode queue. Runtime messages were translated into
  English.
- **CI**: `linux-build.yml` builds Core and the app and runs the tests;
  `linux-release.yml` publishes a portable prerelease for each push to
  `linux-port`.
- **Portable build** (`scripts/linux/make-portable.sh`): bundles Qt, FFmpeg and
  libplacebo with an RPATH, plus the Wi-Fi decoder, `install.sh`,
  `setup-control.sh`, and a usbmuxd built from pinned git commits
  (`scripts/linux/build-usbmuxd.sh`). `setup-usbmuxd.sh` installs that usbmuxd
  with a systemd drop-in and a udev rule override, which settles the usbmuxd
  1.1.1 problem described above for distributions that still ship 1.1.1. The app
  detects the symptom (repeated "stable QuickTime USB interface" failures) and
  tells the user to run it.
- **Green picture on VA-API**: with FFmpeg 6.1, swscale's NV12→NV12 path left
  the chroma plane zeroed; frames already in the target format are now copied
  row by row.
- **Bluetooth control** (`BluetoothControl.{h,cpp}`): the computer becomes a
  BLE HID keyboard and mouse through BlueZ (GATT application, advertisement and
  a NoInputNoOutput pairing agent over D-Bus), with the same report layout as
  the Windows service plus a consumer report for volume and power. It works
  without Developer Mode; AssistiveTouch shows the pointer. Touch control wins
  when it is ready. Tested against a stand-in BlueZ on a private session bus
  (`tests/fake_bluez.py`), and by the owner on a real iPhone.
- **Interface**: a gear button in the bottom bar opens the settings, alongside
  Home, app switcher, lock and volume buttons while controlling; it replaced a
  right-click menu that misbehaved on Qt 6.4.

`src/LinuxShell` (the Avalonia prototype) and `tools/linux-spikes` remain in the
tree as the record of this work but are not built by default or shipped.

## Spike measurements

The numbers below are from this machine (Arch Linux, KWin Wayland, Intel RPL-P
iGPU + NVIDIA RTX 4060 Laptop dual GPU), with a 1170x2532@60 raw H.264 stream of
300 frames generated by `testsrc2`. **They are measurements on this machine, not
general conclusions across hardware.**

### S3: can Avalonia present an image rendered by libplacebo — passed

This was the go/no-go gate for B1 (Avalonia rather than Qt/GTK), and the answer
was **yes**.

Avalonia 12.1.1's `ICompositionGpuInterop` accepts only one image handle type,
`VulkanOpaquePosixFileDescriptor`, and reports only `Semaphores` as its sync
capability (not `TimelineSemaphores`). The handles exported by libplacebo's
`pl_tex_create(export_handle = PL_HANDLE_FD)` and `pl_vulkan_sem_create` meet
both.

| Rendering backend | Image handle type | Result |
|---|---|---|
| `X11RenderingMode.Vulkan` | `VulkanOpaquePosixFileDescriptor` | 300/300 frames presented, PASS |
| `X11RenderingMode.Glx` | `VulkanOpaquePosixFileDescriptor` | 300/300 frames presented, PASS |
| `X11RenderingMode.Egl` | empty list | Cannot import, FAIL |

- Producer GPU cost (`pl_vulkan_release_ex` + render + `pl_vulkan_hold_ex`):
  mean 0.097 ms, p95 0.152 ms.
- End to end (producer + compositor presentation complete): mean 5.9 ms, p95
  6.1 ms. This number is mostly the compositor's vsync wait and **must not be
  read as rendering cost**. The screen is 1920x1080@165Hz.
- `VK_QUEUE_FAMILY_IGNORED` and `VK_QUEUE_FAMILY_EXTERNAL` ownership transfer
  measured the same; since Avalonia's importer sends no acquire barrier,
  `IGNORED` is the one to use. The shim now fixes the queue family to `IGNORED`
  and the managed side no longer exposes that knob.
- **Presentation orientation (added 2026-09-05)**: Avalonia's importer samples
  the shared image's Y axis opposite to libplacebo's rendering direction. A
  gradient does not show it, but the first screenshot of real video was
  vertically mirrored. The shim fixes it by declaring the render target
  `flipped` (`pl_swapchain_frame.flipped = true` in `pl_frame_from_swapchain`).
  **WP5's real renderer must keep this.**

Hard constraints for P5:
1. **The `Egl` rendering backend is unusable**; Linux must force
   `X11RenderingMode.Vulkan` and degrade explicitly when GPU interop is
   unavailable, rather than showing a silent black screen.
2. **The importer must be on the same physical device as the compositor.**
   `ICompositionGpuInterop.DeviceUuid` reports the GPU the compositor chose, the
   iGPU on this machine, while libplacebo prefers the discrete GPU by default.
   The producer must align explicitly with `pl_vulkan_params.device_uuid`, or
   opaque FD memory cannot be shared across physical devices.
3. Avalonia's importer checks that `MemorySize` is **exactly equal to**
   `vkGetImageMemoryRequirements().size` and `MemoryOffset` is 0, and only
   accepts `R8G8B8A8_UNORM` / `B8G8R8A8_UNORM`. libplacebo's `rgba8` export
   meets all three.
4. Avalonia 12.1.1 has an `Avalonia.Wayland` package, but **its rendering
   options have no Vulkan**; `WaylandPlatformOptions` only has `GlProfiles` and
   `UseDmabufSwapchain`. So Wayland sessions should go through XWayland +
   `Avalonia.X11` until upstream adds Vulkan support to the native Wayland
   backend.

### S4: decode → libplacebo render — passed, but zero-copy has hardware constraints

| Combination | Decode | Render GPU | Result | Per frame |
|---|---|---|---|---|
| VAAPI Intel + Vulkan Intel | vaapi | iGPU | **300/300** | 4.10 ms |
| VAAPI Intel + Vulkan Intel + exportable target | vaapi | iGPU | **300/300** | 4.14 ms |
| Software + Vulkan NVIDIA | yuv420p | dGPU | 300/300 | 1.74 ms |
| Software + Vulkan Intel | yuv420p | iGPU | 300/300 | 3.64 ms |
| VAAPI Intel + Vulkan NVIDIA (cross-device) | vaapi | dGPU | **0/360, every map failed** | — |
| VAAPI NVIDIA + Vulkan NVIDIA | vaapi | dGPU | **0/360, every map failed** | — |

**The root cause of the cross-device failure is located (FACT): incompatible
DRM format modifiers.** The dmabuf exported by `av_hwframe_map` carries a
hardware-specific tiling modifier, which `pl_map_avframe_drm` checks with
`pl_fmt_has_modifier`:

- Intel iHD exports modifier `0x0100000000000002` (Intel Y-tiled). Intel Vulkan
  accepts it, NVIDIA Vulkan rejects it.
- NVIDIA VAAPI (`libva-nvidia-driver`) exports modifier `0x0300000000606014`
  (NVIDIA block-linear). NVIDIA Vulkan accepts it, Intel Vulkan rejects it.

**The NVIDIA path has a second, independent blocker**: `libva-nvidia-driver`'s
NV12 chroma plane uses fourcc `RG88`, while libplacebo only registers `GR88`
(the opposite component order), so `pl_find_fourcc(RG88)` returns NULL. Even
with matching modifiers it cannot get through.

Conclusions for P4:
1. The decode device and the render device **must be the same GPU**.
   `VK_EXT_physical_device_drm`'s `renderMinor` should map the Vulkan physical
   device back to `/dev/dri/renderD*` and the VAAPI device be chosen from that,
   rather than hard-coding a node number. On this machine the mapping is
   iGPU→`renderD129`, dGPU→`renderD128`, **contrary to the intuition that the
   iGPU is always 128**.
2. Since S3 requires the render device to equal the compositor's device, the
   chain is fully pinned:
   **compositor GPU → Vulkan physical device → DRM render node → VAAPI device**.
3. NVIDIA + VAAPI has no zero-copy with the current versions, so a software
   fallback is required. Software decoding succeeded on all 300 frames, at
   about 1.4 s of CPU user time per 300 frames at 1170x2532: usable but not a
   long-term solution. NVDEC/CUDA interop or Vulkan Video should be evaluated
   later (this machine's Intel Vulkan **does not support**
   `VK_KHR_video_decode_queue`; NVIDIA does).
4. A render target with `export_handle = PL_HANDLE_FD` shows no noticeable
   performance change (4.10 → 4.14 ms), so the exportable target S3 requires
   does not slow S4's decode and render path.

**End-to-end recheck with the managed probe (2026-09-05, after the shim became
a real decoder and renderer)**: S3's Avalonia probe, with FFmpeg decoding
connected, ran the same material again (1170x2532@60, 30 s, 1800 frames); the
numbers corroborate the C probe's table above:

| Path | Result | Producer per frame | End to end per frame |
|---|---|---|---|
| VAAPI (`h264 (vaapi)`, renderD129) | 1800/1800 PASS | 1.9–3.4 ms | 6.8 ms |
| Forced software | 1800/1800 PASS | 9.0 ms | 12.4 ms |

The report's `decoder: h264 (vaapi)` line and the per-frame difference between
VAAPI and software (about 5–7 ms) together confirm that hardware decoding was
really in effect. The `zero_copy` field is not yet known at `pms_describe` time
(before the first frame), so the probe prints the snapshot from stream setup;
WP5's real renderer, owning the whole lifetime, reports it truthfully.

### S1 / S2: the parts not needing a device passed

- S2 confirmed that this project's own `Plist.cpp` is **byte-compatible** with
  usbmuxd's wire protocol: the AF_UNIX connection succeeds and the
  `ListDevices` reply `length=237 version=1 message=8 tag=1` parses correctly,
  with 0 devices (none attached).
- S1's read-only libusb enumeration path runs, `Apple devices found: 0`.
- Both needed a real device for a conclusion; see "Verification environment"
  below.

## Verification environment

Real devices used to verify the port:

| Device | ProductType family | OS |
|---|---|---|
| iPhone 16 Pro | iPhone17,1 family | iOS 27 Beta 4 |
| iPad Air M3 | iPad15,x family | iPadOS 27 Beta 4 |

> iOS/iPadOS 27 Beta are unreleased systems, and both Apple's private Screen
> Capture protocol and AirPlay behavior may differ from the release versions.
> Conclusions observed on a Beta must be labeled with the OS version and not
> taken as established facts about release versions.

## Safety and risk record

### USB configuration switching

Enabling the hidden QuickTime capture configuration requires sending
`SET_CONFIGURATION` and a vendor request to the device, which triggers USB
re-enumeration. Known effects and handling:

- Linux `usbmuxd` occupies the Apple class `0xFE` interface and may lose the
  device during re-enumeration; the coexistence strategy had to be decided by
  the S1/S2 spike results, not implemented on assumptions.
- Every configuration switch must have an explicit rollback, and the process
  exit paths must force the normal configuration back.
- The operation **does not touch firmware or the boot chain, so there is no risk
  of bricking**. In the worst case the device stays in the capture
  configuration; restarting the device restores it (replugging does not; see
  "A factual correction on how to reset" above).

### Verification order

Real-device verification always goes: read-only enumeration → read descriptors
→ only then one controlled write.

## Reproducing the spikes

Spikes are not built by default. To enable them:

```sh
cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DIPHONEMIRROR_BUILD_LINUX_SPIKES=ON
cmake --build build/linux
```

| Spike | Command |
|---|---|
| S1 | `./build/linux/tools/linux-spikes/iPhoneMirror.Linux.AppleUsbEnumerationProbe` |
| S2 | `./build/linux/tools/linux-spikes/iPhoneMirror.Linux.UsbMuxUnixSocketProbe` |
| S4 | `./build/linux/tools/linux-spikes/iPhoneMirror.Linux.DecodeRenderLatencyProbe <input> [--software] [--device /dev/dri/renderDN] [--vulkan-device NAME] [--export-target] [--frames N] [--verbose]` |

S3/S4 are managed processes needing the .NET SDK and a real compositor, and must
be able to find the CMake-built `libiPhoneMirror.Linux.PlaceboSurfaceShim.so`.
The probe has two modes: without `--input` it runs a fixed number of gradient
frames and prints PASS/FAIL with latency statistics (S3's reproducible measure);
with `--input` it decodes real video and keeps playing (S4's visual check):

```sh
cd tools/linux-spikes/AvaloniaSurfaceProbe

# S3 measure: 300 gradient frames + statistics
LD_LIBRARY_PATH=../../../build/linux/tools/linux-spikes \
  dotnet run -- --frames 300 --rendering-mode vulkan

# S4 measure: real video (add --software to force software decoding, --loop to loop)
LD_LIBRARY_PATH=../../../build/linux/tools/linux-spikes \
  dotnet run -- --input /tmp/ipm_s4/phone_screen.mp4
```

The test material is synthesized so you can "tell at a glance whether it is
right" (frame number/timecode check decoding and sync, a moving square checks
tearing, color bars check color, and whether it is upright checks
presentation orientation):

```sh
tools/linux-spikes/make_test_asset.sh   # generates /tmp/ipm_s4/phone_screen.mp4
```

S3's `global.json` differs from the one at the repository root (this machine's
SDK is 10.0.111, not 10.0.301). This is deliberate: the spikes are not part of
`build.ps1` and not in the Windows release process.

## Third-party components

Third-party components added by this branch and their licenses are recorded in
[`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md). The Linux branch vendors
no prebuilt binaries; every dependency is a system library or built from source.
(The portable build bundles such libraries at packaging time; the usbmuxd stack
is built from pinned upstream commits by `scripts/linux/build-usbmuxd.sh`.)
