# iPhoneMirror architecture

## Data flow

```text
iPhone USB
  ├─ USBMux interface 0xFE
  │    └─ Apple Mobile Device Service :27015
  │         ├─ ListDevices / multi-device / UDID
  │         └─ Lockdown :62078 / pairing / device metadata
  │
  └─ QuickTime interface 0x2A
       └─ per-device libusb0 filter + QtUsbTransport/LibUsb0Transport
            └─ Packet framer
                 └─ QuickTime session state machine
                      ├─ FEED → CMSampleBuffer → AVCC H264
                      │          → Media Foundation → NV12
                      │          → D3D11 Y/UV texture + shader conversion
                      │          → DirectComposition preview
                      └─ EAT! → CMSampleBuffer → 48 kHz PCM
                                 → WASAPI playback / OBS app-audio capture

iPhone/iPad AirPlay (one receiver identity, 5001/7001)
  └─ combined-mode `iPhoneMirror.WirelessHost.exe`
       ├─ screen-mirroring I420/PCM ─ named pipe IPC
       │                            └─ WirelessCaptureSession
       │                                 ├─ I420 → NV12 → shared D3D11 renderer path
       │                                 └─ PCM → shared WASAPI path
       └─ video-app HTTP(S)/HLS URL + playback commands ─ named pipe IPC
                                                          └─ WPF MediaElement playback surface
                                                               └─ playback state → iPhone/iPad
```

## Module boundaries

```text
src/Core (C++ DLL)
├─ Device
│  ├─ AppleUsbDiscovery     SetupAPI, Apple Devices/AMDS state
│  └─ DeviceManager        Multi-device merging, pairing/lockdown metadata
├─ Transport
│  ├─ Socket               Winsock RAII with timeouts
│  ├─ UsbMuxClient         27015/37015 plist protocol
│  ├─ QtUsbTransport       Vendor requests, non-first configuration switch, bulk I/O
│  └─ LibUsb0Transport     Windows libusb0 filter backend
├─ Protocol
│  ├─ Plist                Bounded XML plist
│  ├─ QuickTimePacket      Stream reassembly, FourCC, PING/NEED
│  └─ QuickTimeSession     CWPA/AFMT/CVRP/CLOK/TIME/SKEW state machine
├─ Media
│  ├─ CoreMedia            CMTime, CMSampleBuffer, fdsc, ASBD
│  ├─ H264                 AVCC, SPS/PPS, Annex-B
│  └─ MFDecoder            Annex-B H264 → NV12
├─ Renderer
│  └─ D3D11PreviewRenderer NV12 textures, shader colour conversion, DirectComposition
├─ Audio
│  └─ WasapiRenderer       8–192 kHz, 1–8 channel PCM playback, volume and mute
├─ Capture
│  ├─ CaptureSession       USB QuickTime session
│  └─ WirelessCaptureSession  Wireless host IPC, I420 → NV12, PCM
└─ CoreApi                 Stable C ABI for the GUI and the OBS plugin

src/WirelessHost (separate GPLv3 process)
├─ AirPlayServer runtime   AirPlay/FairPlay, H.264/AAC decoding
└─ IpcProtocol             Bounded two-way named-pipe messages carrying mirrored frames or video casting commands/playback state

src/App (WPF/.NET)
├─ Interop                 C ABI P/Invoke and native preview binding
├─ Models/ViewModels       UI state, device polling, multi-device switching, commands
├─ Services               Read-only external driver detection/manager launch, screenshots, window aspect and preview coordination
└─ MainWindow/Windows      Main window, detached mirror windows, video casting UI, OBS window

src/DriverInstaller (separate WPF/.NET EXE)
├─ DeviceCatalog            Apple lockdown metadata, device selection and parent device state
├─ AppleSupportInstaller    Offline MSI/official installer flow for Apple's own USB support
├─ ElevatedDriverHost       UAC-protected libusb0 install, repair, removal and rollback
├─ DriverLogger             UI log, administrator operation log and MSI log index
└─ Windows                  One-click install, advanced repair, removal and shared prompt windows

Release layout
├─ iPhoneMirror.exe         Reads driver state and runs USB/AirPlay mirroring
├─ iPhoneMirror.Driver.exe  Separate driver installer, started by the main app when needed
└─ Wireless/                GPLv3 wireless host and its isolated AirPlay/FFmpeg runtime
```

On Linux the same Core is built with Linux backends (FFmpeg, libplacebo on
Vulkan, PipeWire, libudev, a usbmuxd client over AF_UNIX) and driven by the Qt
app in `src/LinuxApp`; see [LINUX_APP.md](LINUX_APP.md) and
[LINUX_PORT.md](LINUX_PORT.md).

## Threading model

- The UI thread only updates the interface; device refresh runs in the
  background;
- Each source keeps its own SessionHandle; the main window and several detached
  windows can bind different sources in parallel;
- The USB reader only reads and frames packets; it does not decode;
- The protocol thread keeps the clocks, sends NEED and dispatches FEED/EAT;
- The video decode queue holds at most 1–2 frames and drops old non-key frames
  under load;
- Audio uses a bounded ring buffer; clock drift is corrected from SKEW/PTS;
- Every stop and unplug path can be cancelled and restores the USB
  configuration.
- Screen mirroring and video-app casting share one combined-mode host, routed
  by bounded IPC message types, without sharing device sessions or playback UI
  state;
- The wireless stop event and the parent process handle together ensure that
  no background host is left behind.

## OBS options

1. Window Capture: lowest risk, usable as soon as the preview works;
2. Shared texture/Spout or an OBS source plugin: low copy, but needs extra
   deployment;
3. Windows Media Foundation Virtual Camera: the best user experience, needs
   registration and signing;
4. UDP/RTMP: for remote or cross-process output, not the first choice for the
   lowest local latency.

## Safety and releases

- Apple's own USB driver is never silently replaced; WinUSB/libusbK cannot
  switch to a non-first configuration and must not be chosen by mistake;
- The capture filter driver is installed, signed and removed by a separate
  tool, which records the original driver state;
- The main iPhoneMirror app only reads state: it does not elevate, write
  drivers or modify UpperFilters;
- The strict `libusb0` serial number check for the current device runs only
  right before wired mirroring starts; wireless AirPlay does not read driver
  state;
- The crash recoverer sends the disable request and restores the
  configuration;
- The separate driver manager handles UAC, backups, transactional rollback and
  logging;
- Official GitHub Releases contain the self-contained main app, the separate
  driver manager, an SPDX SBOM, a SHA-256 list and third-party licences;
- All protocol input is treated as untrusted and handled with length limits and
  checked arithmetic.
