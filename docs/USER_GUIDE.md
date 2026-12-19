# iPhoneMirror complete user guide

**English** · [简体中文](USER_GUIDE.zh-CN.md)

This guide is current as of iPhoneMirror v1.6.8 and covers driver
installation, USB wired mirroring, AirPlay wireless screen mirroring, AirPlay
music, video app casting, multiple devices, detached windows, audio,
screenshots, recording and streaming, the virtual camera, the live log and the
advanced USB settings.

> [!NOTE]
> This guide describes the upstream **Windows** application. For the Linux app
> in this fork, see [LINUX_APP.md](LINUX_APP.md).

All screenshots in this guide are lossless PNGs kept at their captured pixel
size, and the Markdown sets no scaled size for them.

> [!IMPORTANT]
> iPhoneMirror uses Apple's private Screen Capture protocol and a compatible
> AirPlay receiver implementation. iOS updates may require adaptation. The
> program is not commercially Authenticode signed, so Windows may show
> SmartScreen or "Unknown publisher" warnings.

> [!NOTE]
> Official builds support only Windows 10/11 x64, not Windows ARM64. The full
> USB path depends on the `libusb-win32` kernel driver, which exists only as
> x64 binaries, and the wireless receiver runtime is currently x64 only too.
> Windows 11 ARM64's x64 app emulation cannot load an x64 kernel driver, so
> running under emulation is not a supported configuration.

## Contents

- [Highlights](#highlights)
- [How it differs from common mirroring tools](#how-it-differs-from-common-mirroring-tools)
- [Bluetooth reverse control](#bluetooth-reverse-control)
- [Install, update and uninstall](#install-update-and-uninstall)
- [Main window](#main-window)
- [Installing and managing the wired driver](#installing-and-managing-the-wired-driver)
- [USB wired mirroring](#usb-wired-mirroring)
- [AirPlay wireless mirroring](#airplay-wireless-mirroring)
- [AirPlay music](#airplay-music)
- [Video app casting](#video-app-casting)
- [Multiple devices and device order](#multiple-devices-and-device-order)
- [Picture, sound and preview tools](#picture-sound-and-preview-tools)
- [Detached windows and full screen](#detached-windows-and-full-screen)
- [Output, streaming and recording](#output-streaming-and-recording)
- [Screenshots and the live log](#screenshots-and-the-live-log)
- [Advanced USB settings](#advanced-usb-settings)
- [Language and shortcuts](#language-and-shortcuts)
- [Troubleshooting](#troubleshooting)

## Highlights

### 1. Shaped for each real iPhone/iPad

iPhoneMirror does not put every device inside the same generic rounded
rectangle. It reads the device's Apple `ProductType`, identifies the model
family and applies the matching screen curve to detached windows:

- iPhone X;
- notched iPhones;
- iPhone 12 mini and 13 mini;
- standard and Max size iPhones;
- Dynamic Island models;
- iPad Pro, iPad Air, iPad mini and the all-screen base iPad;
- devices with a Home button or known square screens keep square corners and
  are never cropped.

The corners are more than window decoration. The core renderer clips the
picture edges by device profile, and the visible outline of detached windows,
drag-resizing and full-screen switching all use the same shape data. Unknown
new models fall back conservatively by aspect ratio, so an iPad is never
clipped with a phone curve. It is an easily overlooked detail of iPhoneMirror
that becomes very noticeable with long use.

The corner parameters are a visual fit to public device appearance and real
picture proportions; Apple does not publish a numeric corner radius for each
screen, so this is model-level visual adaptation, not official Apple industrial
design data.

### 2. One workflow for USB and AirPlay

USB suits low latency, high stability and high picture quality; AirPlay suits
cable-free and ad-hoc connections. Both sources feed the same device list,
preview, sound, screenshots, detached windows and OBS workflow, with no need to
switch between two programs.

### 3. Built for multiple devices

Each device has its own session and its own preview window. You can keep one
device running and start mirroring another from the device list at the same
time; device cards can be reordered with a long press and drag. Several
wireless senders can connect at once too; the program sets no fixed UI limit,
and the real number depends on the computer's CPU/GPU, memory and LAN
bandwidth.

### 4. Local, native, low-latency rendering

USB H.264/CoreMedia and wireless media frames are decoded locally and shown
natively through D3D11/DirectComposition, with no cloud relay. The main
preview, detached windows and full screen use native render targets, reducing
WPF bitmap copies, scaling losses and tearing.

### 5. Driver changes kept apart from mirroring

The main program only checks driver state and never changes system drivers in
the mirroring process. Installation, repair and removal are done by the
separate `iPhoneMirror.Driver.exe`; the default view offers only "Install all
drivers", and an advanced page provides diagnostics, repair, removal and logs,
lowering the risk that ordinary users misconfigure Apple's parent driver.

### 6. A clean window for OBS

The detached preview window shows only the phone's picture, with no buttons,
device list or status panel, so it can be used directly as an OBS "Window
Capture" source. App screenshots read the latest decoded frame and write a PNG,
so the main window, mouse pointer and window borders are never captured.

## How it differs from common mirroring tools

| Aspect | iPhoneMirror | Common general-purpose tools |
|---|---|---|
| Connection | Private USB capture and LAN AirPlay in one app | AirPlay only, or USB and wireless in separate programs |
| Data path | Decoded and rendered locally, no cloud relay | Some depend on accounts, cloud services or remote relays |
| Device shape | Corners and curves matched to the specific iPhone/iPad model family | The same rounded corners, black bars or rectangle for every device |
| Multiple devices | Independent session and window per device, reorderable | Usually designed around one device; switching stops the previous one |
| Wired protocol | A demo, B AirPlay experimental and C i4-compatible, saved per device | Usually one fixed mode with no explicit compatibility choice |
| OBS | Clean native detached window for window capture | Usually requires cropping out app UI or capturing the whole desktop |
| Driver | Separate manager that finds what is missing in one click and can repair or remove | Driver logic hidden inside the main app, with little information on failure |
| Diagnostics | Live log in the main app, separate driver log and explicit error paths | Often just "connection failed" or a generic error code |
| Privacy | USB and AirPlay media stay on this computer and the LAN | Depends on the product; may require sign-in or online services |

These differences do not make iPhoneMirror the better choice in every
situation. It has no built-in recording editor, and it cannot guarantee that
Apple's private protocol stays compatible with every future iOS version.

## Bluetooth reverse control

iPhoneMirror's control path is separate from its mirroring path: the
computer's Bluetooth advertises itself as a standard BLE HID mouse/keyboard
peripheral, and the iPhone/iPad receives mouse pointer and keyboard reports
through the system's AssistiveTouch. No app is needed on the phone and no
jailbreak. This is the same non-jailbreak control approach Wormhole uses.

Before you start, check that:

1. You have Windows 10 1809 or later and a Bluetooth adapter that supports the
   **Peripheral role**. Many desktop Bluetooth adapters only support the
   central role; the app then shows a clear capability error and you can only
   mirror.
2. On the iPhone/iPad, open Settings → Accessibility → Touch → AssistiveTouch,
   turn AssistiveTouch on, and pair the HID device the computer shows under
   "Devices".
3. Select the device, open the "Mirror" panel on the left and click "Enable
   Bluetooth reverse control". Bluetooth advertising and pairing can be done
   before mirroring starts; once mirroring starts, mouse movement, clicks,
   drags, the wheel and common keyboard keys over the main preview are sent to
   the device. While reverse control is on, the Windows cursor is hidden; press
   `F9` to turn it on or off at any time. The wheel direction is reversed to
   match touch habits on the phone. iPhone pointer movement is automatically
   made less sensitive according to screen pixel density; opening a detached
   preview window turns off reverse control in the main window.

Control is limited by the iOS system mouse model: it is mainly single-finger
pointer operation and cannot inject true multi-finger touches or game touch
events. Control advertising stops automatically when mirroring stops; you can
also turn it off by hand in the same panel.

## Install, update and uninstall

### Standard installation

1. Download the latest `iPhoneMirror-Setup-v*-x64.exe` from
   [GitHub Releases](https://github.com/RayrenSX/iPhoneMirror/releases).
2. You can verify the file with `SHA256SUMS.txt` from the same Release.
3. Run the setup wizard. The default folder is `C:\Program Files\iPhoneMirror`,
   which you can change; Start menu shortcuts are always created, and a desktop
   shortcut is optional.
4. If Windows shows SmartScreen, confirm that the file came from the project's
   official Release, then choose "More info" and continue.
5. When setup finishes, start the app from the Start menu. The interface
   language defaults to "Follow system"; you can switch to Simplified Chinese,
   Traditional Chinese (Hong Kong) or English under "Settings → App settings"
   on the left.

For a portable install, download `iPhoneMirror-v*-win-x64.zip`, extract it
completely into an ordinary folder and run `iPhoneMirror.exe`; do not run it
from inside the archive. Both packages include the .NET runtime; do not move
the main program, the core DLL, the `Wireless` folder or the driver manager
separately.

If on another computer the ZIP version's wireless component reports
`avutil-56.dll` as a "Bad Image" with status `0xc0e90002`, Windows code
integrity policy blocked an unsigned DLL downloaded from the Internet; it does
not mean the release file's SHA256 is damaged. Prefer the Setup version. If you
must use the ZIP, delete the extracted folder, tick "Unblock" in the downloaded
ZIP file's Properties, and extract it again completely. Newer versions run a
silent pre-check before starting the wireless receiver and show this advice in
the app.

### Automatic updates

By default the program checks GitHub Releases after every start; a failed check
never blocks mirroring. When a new version is found, the update window shows
the current and latest versions, the publication date and the Markdown release
notes. "Update now" downloads Setup (falling back to the ZIP when there is no
Setup) and shows the percentage, speed and number of segment connections. When
the server supports Range requests up to 8 segments are used in parallel;
otherwise it falls back to a single connection.

Release metadata and the SHA-256 must first come from the official GitHub API
or `raw.githubusercontent.com`, and installation only starts after the download
verifies. Under "About → Update settings" you can turn on automatic selection
of the fastest route: the program first sends a HEAD request to GitHub and all
115 mirrors synced from MoreTools for this version, then downloads a 256 KB
sample from each reachable route and tries them from fastest to slowest by
measured throughput. If the real download makes no progress for 30 seconds in
a row, or hits a network, size, redirect or digest error, it switches to the
next measured route automatically. Mirrors only carry file bytes; they cannot
replace the official digest or loosen verification. The program then closes
the old version, upgrades in place and restarts automatically. After a failed
or interrupted download you can simply retry; leftover temporary files are
cleaned up at the next start. Updating still shows the necessary UAC
administrator prompt, but no PowerShell console window.

"About" on the left lets you check for updates by hand and has "Update
settings" and "Diagnostics" tabs. The startup check, automatic downloads,
resource mirrors, stable release reminders and Beta reminders are all under
"Update settings". The follow-system, dark and light themes are offered only in
the main window under "Settings → App settings"; the About window no longer
repeats the theme options.

![About and updates](images/user-guide/about-update1.png)

![Update settings](images/user-guide/update-settings1.png)

### Uninstall

Remove the program from Windows "Settings → Apps → Installed apps" or the
"Uninstall" entry in the Start menu. The uninstaller removes the program files,
shortcuts and registration, and asks whether to also delete the settings and
downloaded updates in `%LOCALAPPDATA%\iPhoneMirror`; choosing "No" keeps that
user data for a later reinstall.

## Main window

The main window organises its workspace with a navigation bar on the left:

1. **Mirror**: back to the main preview and the current source's actions.
2. **Sources**: opens the sources sidebar, showing device name, model, iOS
   version, connection type and state, where you can refresh, select or reorder
   sources.
3. **Settings**: opens the mirroring settings sidebar for the wireless
   receiver, wired protocol, picture, sound, preview tools and app preferences.
4. **Output**: opens the recording, live streaming and virtual camera settings
   window.
5. **Driver**: opens the separate wired driver manager.
6. **About**: shows the version, checks for updates, sets the update channel and
   opens the diagnostic tools.

The top shows the driver/capture state and one "Start mirroring" or "Stop
mirroring" button that changes with the state; there is no separate pause
button. The centre shows the current source's picture; the status bar at the
bottom shows resolution, frame rate, latency and audio state. The sources
sidebar and the settings sidebar can stay open together; device-specific
settings apply only to the selected source and never overwrite another
device's protocol, quality or audio preferences.

![Main window and mirroring settings](images/user-guide/settings-workspace1.png)

When Windows display scaling is above 100% or a window spans monitors with
different DPI, the main program and the driver manager keep themselves within
the current monitor's work area; an oversized window takes at most 80% of the
available area, so borders and controls never end up off screen.

## Installing and managing the wired driver

Wireless AirPlay needs no USB driver. This section is only about cable
connections.

### One-click installation

1. Connect the iPhone/iPad with a cable, unlock it and choose "Trust This
   Computer".
2. Click "Driver" on the left, or run `iPhoneMirror.Driver.exe` from the same
   folder.
3. Confirm the model, device name and iOS version in the device picker.
4. Click "Install all drivers".
5. The tool checks Apple USB support and the `libusb0` capture filter driver
   for the current device and installs whichever is missing; when Apple's
   parent driver is wrong, it first cleans up the bad configuration, then
   restores the correct parent driver and installs the filter driver.
6. The tool shows a prompt only when you really need to unplug, reconnect,
   unlock or confirm "Trust".

When Apple USB support is missing and no local installer is available, the
driver manager first fetches the official standalone Apple Mobile Device
Support x64 MSI from the Apple Software Update Catalog, verifying its origin,
size and Apple Authenticode signature; only when the standalone package is
unavailable or fails verification does it fall back to the full official
iTunes installer. Downloads that support Range use parallel segments
automatically.

![Driver manager](images/user-guide/driver-manager1.png)

Do not use Zadig to replace the Apple parent device's driver with
WinUSB/libusb. iPhoneMirror needs Apple's `usbccgp` parent driver working
normally and only adds a `libusb0` UpperFilter on the target device instance.

### Advanced driver page

The advanced page is for finding problems; avoid using it repeatedly during
normal mirroring:

- **Refresh**: re-enumerate Apple devices and driver state;
- **Install Apple Devices**: add missing official Apple USB support;
- **Install/Installed**: add the capture filter driver for the current device;
- **Repair**: clean up a damaged or incomplete filter configuration and
  reinstall;
- **Uninstall**: remove the capture filter driver iPhoneMirror uses;
- **Open log**: view the driver manager's UI log and administrator operation
  records.

When you click wired "Start mirroring", the main program checks the parent
driver, UpperFilter, service files and the exact enumeration of the current
device. Any problem cancels this start and opens the driver manager; wireless
connections never trigger these checks.

## USB wired mirroring

### Connecting

1. Connect the iPhone/iPad with a cable that supports data transfer.
2. Keep the device unlocked; on first connection choose "Trust This Computer"
   on the phone and enter the passcode.
3. Click "Sources" on the left, then "Refresh devices" at the bottom of the
   sidebar, and check that the device card shows the right name, model and iOS
   version.
4. Click "Settings" on the left and choose the wired protocol mode before
   starting.
5. In the same sidebar, adjust the local render cap, the local render frame
   rate cap and sound as needed.
6. Click "Start mirroring" at the top of the window.
7. Once mirroring starts, the A/B/C mode choice is hidden so the USB protocol
   state cannot change mid-session.

### A/B/C wired modes

**A, demo mode (recommended)**

- Sends `Valeria=true` and the device's native `DisplaySize`;
- Usually gives the most complete, sharpest phone mirror;
- Video apps cannot switch to AirPlay external playback;
- iOS enters Apple's demo state: the status bar shows demo values for date,
  time and battery.

**B, AirPlay (experimental)**

- Sends `Valeria=false`, with the native size and portrait/landscape
  adaptation;
- Video apps can try switching to external playback;
- The aspect ratio of AirPlay content may not fit perfectly, with cropping,
  black bars or parts missing;
- Special sizes can be set with the advanced USB settings, but wrong values may
  cause a black screen or failed reconnects.

**C, i4 mode**

- Uses a fixed 1565×1565 request, so compatibility is more predictable;
- May produce a picture more easily on some devices or system versions;
- The fixed size limits the sharpness of the source picture, so it is not the
  default recommendation.

The exclamation mark to the right of each option opens its full description.
The mode is saved per device and only affects the current wired device.

### Local picture settings

- **Native**: no cap on the local render size; keeps the most detail;
- **1080p / 720p / 540p**: caps the local presentation size to reduce GPU load;
- **Local render frame rate cap**: only limits the pace of local presentation
  on Windows and never forces the iPhone/iPad to output a fixed frame rate; iOS
  may lower the source frame rate on its own depending on screen activity;
- **Apply picture settings**: updates the current device's render limits
  immediately without renegotiating USB source quality.

These options only affect local presentation; they never make the iPhone
upload a lower-quality USB video stream.

## AirPlay wireless mirroring

The AirPlay receiver starts automatically with the main program; you do not
need to click "Start mirroring" first. While nothing is connected the
"Sources" sidebar does not show an empty AirPlay device; a wireless device
card appears only once a phone connects, and the app switches to it
automatically just once, at connection.

### Setting up the receiver before connecting

1. Connect the computer and the iPhone/iPad to the same trusted LAN.
2. Click "Settings" on the left and set the receiver name and connection
   resolution in the "Wireless AirPlay" area.
3. Choose according to network quality:
   - **Highest quality**: advertises up to 5120×2880 at 60 fps, for
     high-performance computers on stable fast networks;
   - **1080p (recommended)**: 1920×1080 at 60 fps, the balanced default;
   - **720p (smooth)**: 1280×720 at 30 fps;
   - **540p (weak network)**: 960×540 at 30 fps.
4. Click "Apply". The name and resolution are summarised in one confirmation
   window.

Applying the settings restarts AirPlay advertising. If wireless devices are
already connected, all wireless sessions disconnect; as the prompt says,
choose the new receiver name again in the iPhone's Control Center. After a
rename, the phone needs the old DNS-SD cache to expire; if necessary tap "Stop
Mirroring" first and then reopen the screen mirroring list.

### Connecting from the iPhone/iPad

1. Open Control Center.
2. Tap "Screen Mirroring".
3. Choose the receiver name you set; the default is `iPhoneMirror AirPlay`.
4. On first connection, if Windows Firewall asks for network access, allow
   only trusted private networks.
5. Once connected, the wireless device appears in the "Sources" sidebar and is
   selected automatically once.

While a wireless device is selected, the settings sidebar moves the wireless
options to the top; the wired-only local resolution/FPS caps and A/B/C modes
are hidden. Wireless quality must be declared in the AirPlay advertisement
before connecting; after a change, reconnect.

If the iPhone/iPad can see the receiver name but shows "Unable to connect"
right after you choose it, first check that both devices are on the same
non-guest Wi-Fi, turn off VPNs and proxies, and turn off "AP/client isolation"
in the router settings. The installed version automatically allows local-subnet
inbound connections to `iPhoneMirror.WirelessHost.exe`, including TCP `5001`,
`7001`, `7100`, `8090` and UDP `1900`; upgrade or rerun the installer to fix an
older version. For the portable ZIP version, open a terminal as administrator
and run:

```powershell
netsh advfirewall firewall add rule name="iPhoneMirror Wireless AirPlay" dir=in action=allow program="C:\path\to\iPhoneMirror\Wireless\iPhoneMirror.WirelessHost.exe" enable=yes profile=private,public remoteip=localsubnet protocol=TCP localport=5001,7001,7100,8090
netsh advfirewall firewall add rule name="iPhoneMirror Wireless AirPlay" dir=in action=allow program="C:\path\to\iPhoneMirror\Wireless\iPhoneMirror.WirelessHost.exe" enable=yes profile=private,public remoteip=localsubnet protocol=UDP localport=1900
```

Once connected, "Stop mirroring" at the top of the window still ends the
current wireless session. The receiver itself keeps running, waiting for the
next connection.

## AirPlay music

Music uses the same AirPlay receiver but carries audio only; the iPhone's
screen and video are never sent to the computer.

1. Keep the computer and the iPhone/iPad on the same trusted LAN, with
   iPhoneMirror running.
2. Tap the AirPlay audio button in the Music app's player, or in the "Control
   Center → Now Playing" panel.
3. Choose the same receiver name used for screen mirroring; the default is
   `iPhoneMirror AirPlay`.
4. The program creates and selects a wireless source automatically and plays
   the received PCM audio through Windows.

For a music-only session the main preview shows "AirPlay music" and the
resolution area shows "Audio only". Volume, mute and stopping still work;
screenshots, detached preview, refresh and full screen are video tools and are
disabled automatically while there is no video stream. If the sender then
starts screen mirroring, the program switches back to the normal video preview
and enables these tools again.

## Video app casting

Video app casting receives the video a video app sends from its own cast
button; it is not "Control Center → Screen Mirroring". Both use the same
AirPlay receiver, but the program routes them by protocol request: screen
mirroring goes to the device list in the main window, video playback requests
go to a dedicated player inside the main window, and neither is mistaken for
the other's picture source.

Steps:

1. Keep the computer and the iPhone/iPad on the same trusted LAN, with
   iPhoneMirror running.
2. Click "Settings" on the left and check that "Video app casting" shows the
   receiver as ready.
3. In a video app that supports AirPlay, tap its cast button and choose the
   same receiver name as for "Screen Mirroring".
4. Close the player, or stop casting on the phone, to finish; screen mirroring
   is not affected.

The receiver currently supports ordinary video and HLS that apps cast as
HTTP(S) addresses. Content protected by DRM, sign-in state or private protocols
may not play; that does not mean Control Center screen mirroring is broken.

## Multiple devices and device order

- Click a device card in the "Sources" sidebar to switch the current source;
  the settings sidebar follows the current source.
- Hold a card for about 350 ms and drag it; neighbouring cards move aside
  smoothly, and the order is saved when you release.
- Right-click a card other than the current one to "Mirror at the same time"
  without stopping the current device.
- Each device has its own capture state, sound switch and preview window.
- A newly connected wireless device is switched to automatically only once,
  and never keeps stealing the current selection afterwards.
- Adding a second source opens the "Sources" workspace automatically; ordinary
  refreshes or removing a source keep whatever panel you have open.

The program hard-codes no limit on wireless or total devices, but every extra
stream needs its own decoding, rendering and network/USB bandwidth. If frames
drop, first lower the wireless advertisement, turn off sound you do not need
and reduce the number of high-resolution windows shown at once.

## Picture, sound and preview tools

### Sound

- With "Play sound on Windows" ticked, the current device's PCM goes to the
  Windows default playback device;
- The volume slider only changes local playback volume;
- Turning sound off does not affect video capture;
- With several devices running, control each one's sound from the context menu
  of its detached window.

### Preview and OBS tools

- **Refresh picture**: forces the current preview to redraw, useful when the
  picture did not update after a window was restored;
- **Full-screen preview**: the current device goes full screen;
- **Detached window**: opens a clean preview with no title bar or controls;
- **Screenshot**: saves Core's latest frame as a PNG, without any app UI.

## Detached windows and full screen

Detached windows scale to the device's real picture proportions and keep the
ratio while you drag their edges. Their corners come from the device model and
are not generic decorative corners. Devices with known square screens keep
square corners; you can also remove or restore the corners by hand from the
context menu.

Detached window controls:

- drag any movable area of the window to move it;
- drag the edges and corners to resize proportionally;
- double-click the window, press `F11` or `Alt+Enter` to enter or leave full
  screen;
- press `Esc` to leave full screen;
- the context menu offers always on top, lock window, remove/restore corners,
  rotate left, rotate right, mute and close.

With only one device connected, the "Mute" submenu shows only "Mute this
window"; with more than one it adds "Mute other windows", so you can keep the
current device's sound and quickly silence the other sessions.

## Output, streaming and recording

Once mirroring has started, click "Output" on the left to:

- record the current mirrored picture as MP4;
- stream to an RTMP, SRT or WebRTC/WHIP endpoint;
- install and start `iPhoneMirror Virtual Camera`, for OBS, meeting software
  and browsers to choose.

![Output settings](images/user-guide/output-recording1.png)

Recording, streaming and the virtual camera default to the current preview's
real output resolution; change the size by hand in the matching tab when
needed.

"Start recording" records into a temporary file immediately; after "Stop
output" and once the MP4 is finalised, you choose where to save it and its file
name. Cancelling the save does not delete the recording: you are asked again
when the window reopens or the app restarts. Mirrored audio is included when
available; MP4, RTMP and SRT use AAC, WHIP uses Opus. Audio being unavailable
never blocks video-only recording or streaming. The virtual camera provides
video only; for sound, OBS 30.1+ can add "Application Audio Capture" with
`iPhoneMirror.exe`. Capturing the detached window remains the stable fallback
that needs no virtual camera installed:

1. In iPhoneMirror, open a "Detached window" for the target device.
2. In OBS, add a "Window Capture".
3. Choose the detached preview window whose title contains `iPhoneMirror` and
   the device name.
4. Prefer the Windows Graphics Capture method.
5. In OBS, use "Transform → Fit to screen".

If OBS already captures desktop audio, do not capture the same iPhoneMirror
output again, or you will get an echo. On multi-GPU laptops, run OBS and
iPhoneMirror on the same GPU. See the [OBS output notes](OBS_OUTPUT.md) for
details.

## Screenshots and the live log

"Screenshot" first opens a save dialog and saves a PNG. It reads the latest
decoded frame directly, so it never includes the mouse pointer, main window
borders, buttons or the log. When no valid video frame has arrived, it says "No
picture available" instead of saving a black placeholder.

Press `Ctrl+L` to show or hide the live log. The log helps confirm:

- whether the Apple device was enumerated;
- whether the USB handshake completed;
- whether AirPlay received connection and media requests;
- whether the decoder received valid frames;
- whether cleanup completed on device switch or stop.

"Clear view" only clears what is displayed. The main program's capture log
and the driver manager's log stay on disk; when reporting a problem, include
the time of the error, the connection type, the device model and the iOS
version, and do not publicly paste full UDIDs, pairing records or USB captures.

Driver manager logs:

- `%LOCALAPPDATA%\iPhoneMirror.Driver\Logs\driver-ui.log`
- `%ProgramData%\iPhoneMirror.Driver`

![Diagnostics and live log](images/user-guide/update-date.png)

## Advanced USB settings

Advanced settings apply only to wired devices and are shown only before the
current device starts mirroring.

1. Click the version number at the bottom right of the main window 5 times in
   a row.
2. Click "Settings" on the left, then "Advanced settings" at the bottom of the
   settings sidebar.
3. Enter the USB request width and height, from 16 to 8192.
4. After "Apply", this device ignores the ordinary picture presets and uses the
   custom QuickTime/HPD1 size directly.
5. Click "Turn off advanced mode" to return to the ordinary presets.

> [!WARNING]
> Custom sizes are a protocol experiment. A wrong width, height or orientation,
> or a size the device does not support, can cause a black screen, cropping,
> failed USB reconnects, or even require unplugging and reconnecting the
> device. For everyday use prefer A demo mode and native quality.

## Language and shortcuts

Click "Settings" on the left and, under "App settings", choose "Follow
system", Simplified Chinese, Traditional Chinese (Hong Kong) or English, and
switch between the follow-system, dark and light themes. Changing the theme
also refreshes the backgrounds of open child windows such as output, about,
update, prompts and the driver manager. A driver manager opened from the main
program inherits its current language; started on its own, it uses the system
or saved language setting.

| Shortcut | Action |
|---|---|
| `F11` / `Esc` | Enter/leave full screen |
| `Alt+Enter` | Detached window full screen on/off |
| `F5` | Refresh devices |
| `Ctrl+R` | Force-refresh the current picture |
| `Ctrl+Shift+P` | Open a detached preview of the current device |
| `Ctrl+L` | Show/hide the live log |
| `Ctrl+M` | Mute/unmute the current device |
| `Ctrl+S` | Screenshot |

## Troubleshooting

### The wired device is listed, but the picture is black after starting

If the home screen mirrors normally after starting, but the picture turns
black and stays black when you open a video app such as beIN CONNECT, it is
usually iOS's DRM/FairPlay protection. When this session has already shown a
normal picture and then receives a nearly all-black, chroma-neutral picture for
at least 8 seconds in a row, iPhoneMirror shows a notice and keeps the
mirroring session connected; depending on the source app's policy, USB audio
may continue or may be unavailable too. When you return to an ordinary screen,
the notice and the black-screen explanation close automatically. Long black
scenes in normal films, all-black pages, the lock screen or picture output
problems can look similar, so the notice only means "possibly protected
content", and the app never tries to bypass protection enforced by iOS or the
content provider.

If no protected-content notice appears, or even the home screen stays black,
troubleshoot an ordinary capture failure:

1. Check that the phone is unlocked and trusts the computer.
2. Open the driver manager, choose the exact model and device name, and run
   "Install all drivers".
3. Unplug and reconnect the cable when prompted.
4. Use A demo mode and "Native" quality by default.
5. Open the live log and check that the USB handshake and H.264 decoder
   initialisation completed.
6. If it still fails, try another data-capable cable and another USB port on
   the computer.

### iPhoneMirror is missing from the wireless list

1. Check that the computer and phone are on the same LAN, and turn off guest
   networks/AP isolation.
2. Check that the Windows network type is "Private network".
3. Open "Settings" on the left, change the receiver name and click "Apply",
   then wait for the receiver to be advertised again.
4. Stop the old screen mirroring on the phone first, then reopen the list.
5. Check that the firewall allows `iPhoneMirror.WirelessHost.exe` on private
   networks.

### The wireless component reports "Bad Image" or `0xc0e90002`

1. Check that the error code is `0xc0e90002`; it means Windows code integrity
   policy blocked the file, not a bitness mismatch.
2. Download and run `iPhoneMirror-Setup-v*-x64.exe` from the same Release
   instead of continuing to use the old ZIP folder.
3. If you must use the portable version, delete the old extracted folder, tick
   "Unblock" in the original ZIP's Properties, then extract it.
4. Verify the ZIP with the Release's `SHA256SUMS.txt`; download again if the
   hash does not match.
5. Computers managed by an organisation's WDAC policy may still block
   components without a commercial signature; an administrator must approve the
   publisher or path.

### The wireless picture stutters or the frame rate is low

1. Before connecting, change the AirPlay format to 720p 30 fps or 540p 30 fps.
2. Use 5 GHz/6 GHz Wi-Fi where possible, and connect the computer to the
   router by cable.
3. Reduce the number of wireless devices connected at once.
4. Close preview windows and sound you do not need.
5. After changing the format, reconnect from the iPhone; a running session is
   not downgraded automatically.

### The name on the phone does not update

"Apply" restarts advertising. iOS may briefly cache the old DNS-SD name; stop
mirroring, wait a few seconds, then reopen "Control Center → Screen
Mirroring". Names accept only safe ASCII characters; invalid characters are
removed automatically.

### OBS captures a black picture

1. Use a "Detached window" rather than capturing the preview area of the main
   window.
2. Change the capture method to Windows Graphics Capture.
3. Run OBS and iPhoneMirror on the same GPU.
4. Check that the detached window itself shows a picture before creating the
   OBS source.

### Driver errors you would rather not troubleshoot yourself

You can join QQ group **1050045279** to share logs and device environments, or
first complete one normal wired mirroring session with i4 AirPlayer so that
Apple's driver environment is initialised, then return to iPhoneMirror. Hide
UDIDs, serial numbers and notification content before sharing screenshots or
logs.

## Security and privacy

- USB video, AirPlay video and audio are processed on this computer and never
  pass through an iPhoneMirror cloud relay;
- AirPlay is still a LAN service and should only be turned on in trusted
  private networks;
- Do not publish UDIDs, pairing records, full driver instance paths or USB
  captures;
- Driver installation, repair and removal need administrator rights; normal
  mirroring in the main program never modifies system drivers;
- This project is not affiliated with, sponsored or endorsed by Apple Inc.
