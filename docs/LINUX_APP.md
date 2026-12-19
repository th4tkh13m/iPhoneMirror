<!-- SPDX-License-Identifier: GPL-3.0-only -->

# iPhone Mirror for Linux

A window that shows the screen of an iPhone or iPad and plays its audio, over a
USB cable or over Wi-Fi, and optionally controls it with the mouse and
keyboard.

## Requirements

- Qt 6.4 or later (Gui, Qml, Quick, Quick Controls 2)
- Vulkan 1.2 with `VK_KHR_external_memory_fd`, plus the Vulkan headers to
  build. `VK_KHR_external_semaphore_fd` is used when the driver has it; without
  it (Mesa's lavapipe, some virtual GPUs) the picture is handed over with a
  wait on the CPU instead
- libusb, OpenSSL, libudev, FFmpeg 6.1 or later, PipeWire, libplacebo 6 or
  later; CMake 3.25 or later and Ninja
- A `usbmuxd` that supports the capture configuration. Release 1.1.1 does not.
  Commit `3ded00c` is the one verified here (see `LINUX_PORT.md`)
- The udev rule, so your session may open the device:

```sh
sudo install -m 0644 tools/linux/70-iphonemirror.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
```

Hardware decoding uses Vulkan Video when the GPU offers it, then VA-API, then
software.

On Ubuntu 24.04 or Debian 13 the build dependencies are:

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
    libusb-1.0-0-dev libssl-dev libudev-dev libavcodec-dev libavutil-dev \
    libswscale-dev libavformat-dev libpipewire-0.3-dev libplacebo-dev \
    libvulkan-dev qt6-base-dev qt6-base-private-dev qt6-declarative-dev \
    qml6-module-qtquick qml6-module-qtquick-controls \
    qml6-module-qtquick-layouts qml6-module-qtquick-templates \
    qml6-module-qtquick-window qml6-module-qtqml-workerscript
```

If CMake prints `LinuxApp: Qt 6.4+ or Vulkan not found; skipping the window`,
one of the Qt or Vulkan development packages is missing.

## Build and install

```sh
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=$HOME/.local
cmake --build build/release
cmake --install build/release
```

`ctest --test-dir build/release --output-on-failure` runs the tests; none
needs a device or a GPU.

This installs `iphonemirror`, its library, an icon and an "iPhone Mirror"
launcher entry. To uninstall, delete the files listed in
`build/release/install_manifest.txt`.

### Portable build

`scripts/linux/make-portable.sh [output-dir]` (needs `patchelf`) builds a
folder and tarball that carry their own Qt, FFmpeg and libplacebo, so the
app runs on distributions with other versions of them. The host still needs
a Vulkan driver, X11 or Wayland, fontconfig, PipeWire, libudev, libusb and
usbmuxd. Start it with `./iphonemirror` in the unpacked folder, or run
`./install.sh` to add a menu entry and the `iphonemirror` command. Set
`IPHONEMIRROR_DECODER` to a decoder built by `setup-wireless.sh` to ship it in
the folder, so Wi-Fi mirroring needs no build on the user's machine, and
`IPHONEMIRROR_USBMUXD` to the folder `scripts/linux/build-usbmuxd.sh` made to
ship a usbmuxd with capture support. `sudo ./setup-usbmuxd.sh` in the
portable folder then points the system's usbmuxd service at it through a
systemd drop-in and a udev rule in `/etc`; `--uninstall` undoes that.

Every push to the Linux branches runs `.github/workflows/linux-release.yml`,
which builds this folder (with the decoder) and publishes it as a
`linux-<version>` pre-release.

## Use

Plug in the device, unlock it, tap **Trust** the first time, and start
**iPhone Mirror**. The window waits for a device, follows its shape when it
rotates, and reconnects after an unplug or failure.

| Action | Control |
|---|---|
| Settings | Move the mouse, then the gear at the bottom |
| Mute | M |
| Screenshot (saved to `Pictures/iPhoneMirror`, at window resolution) | S |
| Borderless window with rounded corners | B |
| Move a borderless window | Drag the picture |
| Full screen | F11 or double click; Esc leaves |
| Switch between cable and Wi-Fi | Ctrl+W |
| Quit | Ctrl+Q |

On Wayland, use KWin's window menu (Alt+F3) to keep the window above others.

Options: `--device <udid>` picks one device; `--wireless` starts over Wi-Fi;
`--stats` prints frame counters for the cable connection.

To check the window and the GPU path without a device, show a raw NV12 picture:

```sh
ffmpeg -f lavfi -i testsrc2=size=390x844 -frames:v 1 -pix_fmt nv12 -f rawvideo test.nv12
iphonemirror --test-image 390x844:test.nv12
```

While mirroring, iOS shows a demonstration status bar (9:41 and placeholder
date and battery values). This comes with the capture mode in use and ends with
the session.

## Control

Control is off until you turn it on (the gear at the bottom, or Ctrl+K).

Set it up once:

1. `sh scripts/linux/setup-control.sh` installs the helper's Python packages
   into `~/.local/share/iphonemirror/venv` (needs `uv`).
2. Needs iOS or iPadOS 17.4 or later. Turn control on; the app asks the device
   to show the **Developer Mode** switch. On the device open Settings → Privacy &
   Security → Developer Mode, turn it on, restart and confirm, then **Retry**.
3. The first start prepares Apple's developer disk image: it is downloaded from
   the `doronz88/DeveloperDiskImage` GitHub repository into
   `~/.cache/iphonemirror` and signed for the device by Apple's server, which
   receives device identifiers. If that image is rejected, the bridge's fallback
   may download through third-party GitHub mirrors, checking file hashes.

Developer Mode lowers the device's protection against development tools. Turn it
off when you no longer need control.

| While controlling | Input |
|---|---|
| Tap, swipe | Left click, drag; the wheel drags too |
| Type | The keyboard; Ctrl acts as Command |
| Paste the computer's clipboard | Ctrl+V |
| Home / app switcher | Ctrl+H / Ctrl+Shift+H |
| Search | Ctrl+Space |
| Side button | Ctrl+L |
| Volume | Ctrl+Up / Ctrl+Down |
| Settings | The gear at the bottom (move the mouse to show it); the bar also has Home, app switcher, lock and volume |
| Mute, screenshot, borderless | Ctrl+M, Ctrl+S, Ctrl+B |
| Control off | Ctrl+K |

Plain letters and double click go to the device while controlling. Move a
borderless window with Meta+drag. Shortcuts that Plasma claims never reach the
app. The helper's log is `~/.local/state/iPhoneMirror/bridge.log`.

## Bluetooth control

Without Developer Mode, the computer can act as a Bluetooth keyboard and mouse
for the device instead. This works on any iOS or iPadOS version with
AssistiveTouch, needs a Bluetooth LE adapter and BlueZ (`bluetoothd`), and
needs no setup script.

1. Open the settings (the gear at the bottom) and turn on **Bluetooth keyboard
   and mouse**. The computer
   starts advertising as **iPhone Mirror**.
2. On the device open Settings › Bluetooth and connect to it. The device list
   may show the computer's own Bluetooth name (`bluetoothctl show`) instead.
   Accept the pairing request.
3. Turn on Settings › Accessibility › Touch › AssistiveTouch to see the
   pointer.

Bluetooth control only acts while control over the cable or Wi-Fi is not ready;
when both are on, touch control wins. The choice and the pointer settings are
remembered.

| With Bluetooth | Input |
|---|---|
| Move the device's pointer | Move the mouse over the picture |
| Tap, drag | Left click, drag |
| Scroll | Wheel |
| Type, paste | The keyboard, Ctrl+V |
| Home / app switcher / search | Ctrl+H / Ctrl+Shift+H / Ctrl+Space |
| Control Center / Notification Center | Ctrl+Shift+C / Ctrl+Shift+N |
| Lock, volume | Ctrl+L, Ctrl+Up / Ctrl+Down |
| Line the pointer up again | Ctrl+Shift+A, or move out of the picture and back |

The device's pointer moves relative to its last position, so the app pushes it
into a corner first and follows from there. If it drifts, line it up again. If
it moves too far or too little, change **Pointer speed** in the
settings. If the pointer moves the wrong way in landscape, toggle
**Landscape turned left**.

To forget the pairing, remove **iPhone Mirror** on the device and the device in
`bluetoothctl` (`remove <address>`).

## Wi-Fi

The cable is needed once, to set things up. Mirroring over Wi-Fi needs iOS or
iPadOS 27 or later.

1. Set up **Control** above, and turn control on once with the cable connected.
   That saves a wireless pairing on this computer.
2. `sh scripts/linux/setup-wireless.sh` builds the decoder. It downloads FFmpeg's
   source from ffmpeg.org, checks it against a pinned hash and patches it, since
   the device changes its encoded resolution mid-stream. It needs `gcc`, `make`,
   `patch` and `curl`; with `nasm` the decoder uses much less CPU.
3. Install or reinstall the app, unplug the cable, keep the device awake and on
   the same network, then choose **Connect over Wi-Fi** (Ctrl+W). The choice is
   remembered.

The picture and sound come over the same developer connection as control, so
that connection is open while mirroring even when control is off. As with
control, the helper reads the device's clipboard while connected. Video is
decoded in software.

If several devices have been paired, the most recently paired one is used unless
`--device` names another.

## Troubleshooting

| Symptom | Try |
|---|---|
| "Connect your iPhone" although plugged in | `lsusb -d 05ac:` must list it and `systemctl is-active usbmuxd` should say `active`; check the cable |
| "Connecting…" does not end, or "usbmuxd cannot start screen capture" | The system's usbmuxd is 1.1.1 (`usbmuxd --version`). In the portable build, run `sudo ./setup-usbmuxd.sh` and replug; from source, build one with `scripts/linux/build-usbmuxd.sh`. Otherwise unlock the device and check `idevicepair validate` |
| "Nothing is arriving from your iPhone" | Unlock the device. The session restarts on its own |
| The picture stays frozen although the screen changed | The gear, then **Reconnect** |
| Repeated "Connection lost" | Reconnect the cable, then restart the device |
| Black picture on some videos | Protected content cannot be mirrored |
| Wi-Fi: "Looking for your iPhone" does not end | Wake the device; both must be on the same network, and the network must allow devices to find each other |
| Wi-Fi: "No picture yet" | Unlock the device |
| Bluetooth: "The Bluetooth service (bluetoothd) is not running" | Install BlueZ (`sudo apt install bluez`) and `sudo systemctl enable --now bluetooth` |
| Bluetooth: the device does not list the computer | Unblock it with `rfkill unblock bluetooth`; turn Bluetooth control off and on; on the device, forget an old pairing |
| Bluetooth: connected but no pointer | Turn on AssistiveTouch |

The log is `~/.local/state/iPhoneMirror/core.log`. Device serials are hashed in
it.

## Verification on a real device

Confirmed by hand on one iPhone: sound, landscape rotation, lock and unlock, and
unplugging and replugging the cable.

Mirroring over Wi-Fi was reported working in a hand test; sound, rotation,
control and switching between cable and Wi-Fi were not recorded one by one.

Not tested: the notice for protected content, and whether such content is
detected on live video.

## How it works

Over Wi-Fi, `tools/linux_wireless/wireless_bridge.py` runs the touch bridge and
passes the device's HEVC screen and AAC-ELD sound streams to a separate decoder
process, which writes frames to private Unix sockets the app listens on. The
rest of this section describes the cable connection.

`CaptureSession` (shared with Windows) talks to the device and decodes with
FFmpeg. libplacebo renders each new frame at the window's size into an
exportable Vulkan image. The Qt window imports that image and its two
semaphores, copies it on the GPU into its own texture, and draws it. See
`LINUX_VULKAN_VIDEO.md` for the zero-copy path.

When a frame is late, the Linux session asks for it again right away. If video
still stops, it reconnects the stream: after 2.5 seconds when
audio has stopped too, otherwise after 5 seconds.

An interrupted run can leave the device in a half-open session that sends audio
but no picture. The app detects this and resets the device's USB port.
