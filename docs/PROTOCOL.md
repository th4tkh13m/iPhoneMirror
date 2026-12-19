# QuickTime iOS Screen Capture protocol analysis

## 1. Summary

QuickTime wired mirroring is not AirPlay, nor an ordinary lockdown service. It
consists of two separate USB channels:

1. **Device management channel**: USBMux/lockdown, for the UDID, pairing,
   device name, ProductType and iOS version;
2. **Audio/video channel**: the iPhone's hidden USB configuration, interface
   subclass `0x2A`, which exchanges the private QuickTime/CoreMedia protocol
   over its own bulk IN/OUT endpoints.

The hard part on Windows is not H264 decoding but how to send the vendor
control request, switch to the hidden configuration and claim the `0x2A`
interface without breaking Apple's own driver.

## 2. USB configuration and transport flow

On a normal connection the iPhone exposes a vendor-specific
(`bInterfaceClass = 0xFF`) USBMux interface, subclass `0xFE`, with a pair of
bulk IN/OUT endpoints.

The host sends this vendor control request to the device:

```text
bmRequestType = 0x40  (Host → Device, Vendor, Device)
bRequest      = 0x52
wValue        = 0x0000
wIndex        = 0x0002
payload       = empty
```

The device re-enumerates with an additional hidden configuration. The new
configuration contains an interface of subclass `0x2A` and extra bulk IN/OUT
endpoints used for the audio/video protocol; the original USBMux endpoints
remain. To shut down, send the same request with `wIndex = 0`, then switch back
to the USBMux configuration.

Measured on iPhone18,3 / iOS 26.5.2: before activation there are 4
configurations, and configuration 4 has an extra interface of subclass `0xFD`;
after the activation request configuration 5 appears, and the real QuickTime
interface is `class=0xFF, subclass=0x2A, interface=2`, bulk IN=`0x86`,
OUT=`0x05`. The `0xFD` interface seen before activation must therefore not be
taken for the screen stream interface.

The Windows reference repository modifies usbmuxd: when it finds a device it
sends `0x40/0x52/0/2`, and it moves its own usbmux TCP listening port to
`37015` to avoid Apple's `27015`. **Port 37015 itself carries no audio or
video**; the C++ core still claims the `0x2A` endpoints directly through
libusb-win32.

On Linux the system usbmuxd is used over `/var/run/usbmuxd`; it must be a
version that supports the capture ("Valeria") configuration. See
[LINUX_APP.md](LINUX_APP.md).

## 3. USBMux and device information

Apple's own Windows service normally provides the usbmux plist protocol on
`127.0.0.1:27015`. Every request has a 16-byte little-endian header:

```text
uint32 totalLength
uint32 protocolVersion = 1
uint32 messageType     = 8 (plist)
uint32 tag
UTF-8 XML plist
```

`ListDevices` returns the DeviceID, SerialNumber/UDID, ConnectionType and so
on. A `Connect` follows, where DeviceID names the device and PortNumber is the
iOS port in network byte order. After connecting to 62078 the socket becomes a
lockdown tunnel; lockdown plists use a 4-byte big-endian length prefix.

iPhoneMirror currently uses:

- `ListDevices`: multiple devices and UDIDs;
- `ReadPairRecord`: whether the host has a pairing record;
- lockdown `GetValue`: DeviceName, ProductType, ProductVersion;
- lockdown reachability: a hint whether the device is unlocked and trusts the
  host.

A pairing record existing does not mean the device will accept the current
session, so the UI shows "pairing record present" and "lockdown reachable"
separately. Full trust validation also needs to read the PairRecord, run
ValidatePair and StartSession, and enable SSL as the response requires.

## 4. Audio/video session state machine

After claiming the QuickTime bulk endpoints, the host proceeds in this order:

1. The device sends `PING`; the host replies with the same PING;
2. The device sends `SYNC/CWPA`, containing the device audio clock reference;
   the host creates a local audio clock and sends `RPLY`;
3. The host sends `ASYN/HPD1`, giving the display size and the Valeria/demo
   mode capability;
4. The host sends `ASYN/HPA1`, referencing the device audio clock and
   requesting audio;
5. The device sends `SYNC/AFMT`, normally a 48 kHz LPCM ASBD; the host replies
   with Error=0;
6. The device sends `SYNC/CVRP`, containing the video clock reference, queue
   watermarks and the first FormatDescription;
7. The host replies with its local video clock and sends `ASYN/NEED`;
8. The device sends clock and property messages such as SPRP, CLOK, TIME, TBAS
   and SRAT;
9. The device keeps sending `ASYN/FEED` (video) and `ASYN/EAT!` (audio);
10. For every FEED received, the host sends another `NEED` with the device
    video clock reference, maintaining back-pressure.

The stop sequence is HPA0, HPD0, handling STOP/RPLY and RELS, then releasing
the interface and restoring the USBMux configuration.

## 5. Packet format and byte order

The USB audio/video stream consists of length-prefixed frames:

```text
uint32_le totalLengthIncludingThisField
uint32_le magic
...
```

Apple FourCC values use display order, for example `ASYN = 0x6173796e`, but the
integer is written little-endian, so the bytes on the wire are `6e 79 73 61`.
A fixed capture example:

```text
10 00 00 00 67 6e 69 70 00 00 00 00 01 00 00 00
| length=16 |   PING wire bytes  | zero       | one |
```

Main messages:

- PING: handshake;
- SYNC: needs an RPLY; offset 12 holds CWPA/AFMT/CVRP/CLOK/TIME/SKEW/STOP;
- ASYN: no direct RPLY; offset 12 holds HPD1/HPA1/NEED/FEED/EAT!/SPRP and
  others;
- RPLY: carries a 64-bit correlation id.

iPhoneMirror's `StreamDecoder` accepts arbitrary USB read boundaries: one read
may contain half a packet, one packet or several packets. The Windows reference
implementation only handles several complete packets and marks packets that
span reads with a TODO, which is a stability risk at high bit rates.

## 6. CoreMedia serialisation

FEED/EAT outer layer:

```text
ASYN | clockRef | FEED/EAT! | uint32 sampleBufferLength | sbuf | chunks...
```

Inside `sbuf` there is a sequence of
`uint32_le length + uint32_le magic + payload`:

- `opts`: OutputPresentationTimestamp (CMTime);
- `stia`: array of CMSampleTimingInfo, each holding three CMTimes:
  Duration/PTS/DTS;
- `sdat`: encoded video or PCM audio bytes;
- `nsmp`: number of samples;
- `ssiz`: array of sample sizes; a single entry can stand for a uniform size;
- `fdsc`: CMFormatDescription;
- `satt` / `sary`: sample attachments.

CMTime is a 24-byte little-endian structure:

```text
int64 value
int32 timescale
uint32 flags
int64 epoch
```

The video fdsc contains `mdia=vide`, `vdim`, `codc=avc1` and `extn`. The extn
dictionary holds the AVCDecoderConfigurationRecord, which contains the NAL
length field width, SPS and PPS.

The audio fdsc contains `mdia=soun` and a 40-byte
AudioStreamBasicDescription. The real upstream fixture is:

```text
sampleRate       48000
format           lpcm
formatFlags      76
bytesPerPacket   4
framesPerPacket  1
bytesPerFrame    4
channels         2
bitsPerChannel   16
```

QuickTime system audio is therefore normally not AAC but uncompressed 48 kHz
two-channel 16-bit PCM. WAV output only needs a WAV header; OBS can be fed
through WASAPI or a shared-memory audio source, and RTMP needs AAC encoding.

## 7. H264 stream

Video `sdat` uses AVCC: each NALU is preceded by a big-endian length (usually 4
bytes), not an Annex-B start code. Decoding:

1. Extract SPS/PPS and the NAL length width from the
   fdsc/AVCDecoderConfigurationRecord;
2. Validate each length prefix in the sample;
3. The Windows H264 MFT requires Annex-B: the SPS/PPS in the sequence header
   and every NALU in each sample must be rewritten with `00 00 00 01` start
   codes; the AVCDecoderConfigurationRecord cannot be passed directly;
4. Annex-B consumers such as UDP or files use the same conversion;
5. NAL type 5 is IDR and can be used for key frame and reconnect detection.

The HPD1 `DisplaySize` is a QuickTime host capability/display parameter, not a
reliable control of the USB encoding resolution. The real vdim and timing the
device sends are the final source resolution and frame rate; the upstream
capture example is 1126×2436 with Duration=1/60. The GUI's 1080p/720p/540p
settings only cap local D3D11 rendering on Windows; they no longer rewrite HPD1
and never reconnect USB to switch settings.

Wired sessions split HPD1 into three modes, saved per device:

- A, demo mode (default): sends `Valeria=true + native DisplaySize` to start
  video, without the later display reconfiguration; the cost is that the iOS
  status bar shows demo values for date, time and battery;
- B, AirPlay experimental mode: sends `Valeria=false + DisplaySize`, by default
  the model's native size, and keeps first-frame probing, orientation detection
  and adaptive HPD0/HPD1 reconfiguration; advanced mode can override the
  initial size;
- C, i4-compatible mode: sends `Valeria=false + DisplaySize=1565×1565` without
  adaptive reconfiguration, trading a fixed negotiation for compatibility at
  the cost of a less sharp source picture.

## 8. Windows redesign

The reference implementation is not ported directly, because:

- the libusb-win32 code and driver are old, and replacing Apple's driver
  outright breaks normal device functions;
- the reference reader cannot reassemble large packets that span USB reads;
- the CoreMedia parsing uses unaligned raw pointers, and several lengths are
  not validated first;
- SPS/PPS extraction has a small-array underflow and swapped field names;
- thread state and error propagation are insufficient for a GUI/multi-device
  production environment;
- the HPD1 resolution is hard-coded to 2160×3840, which does not reflect the
  real output capability.

iPhoneMirror's design:

- Apple's own 27015 only handles discovery, pairing and lockdown;
- a separate QtUsbTransport handles the control request and the `0x2A` bulk
  endpoints, with a replaceable driver backend;
- each device has its own CaptureSession and cancellation token;
- every length, multiplication and offset is validated before reading, with a
  packet size limit;
- H264 is decoded by Media Foundation to NV12 and rendered with D3D11 (FFmpeg
  and libplacebo on Linux);
- audio stays PCM, and the output layer produces WAV/AAC as needed;
- OBS uses a stable window first, then a Media Foundation Virtual Camera.

Plain WinUSB/libusbK cannot be the final answer: libusb's official Windows
documentation states that WinUSB and libusbK cannot switch a device to a
configuration other than the first, and QuickTime depends on exactly such a
dynamically added later configuration. The libusb0 filter mode known to work is
also marked as problematic upstream, and UsbDk carries stability warnings too.
The driver choice must therefore rest on real-device stress tests, signing and
rollback, not merely on the API compiling.

Reference: https://github.com/libusb/libusb/wiki/Windows

## 9. Compatibility risks

The protocol is reverse-engineered, not a public Apple API. Apple can change
the vendor request, USB descriptors, message fields or encoding in any iOS
version. The original project's release notes mostly stop in 2020, and
although the Windows repository was released in 2025, there is no public
automated matrix of iPhone 15/16/17 with iOS 17/18/26.

Every target system therefore needs real-device regression testing:
connection/re-enumeration, lock/unlock, portrait/landscape, 60 fps, incoming
calls/audio routing, app DRM, long runs, unplug/reconnect, multiple devices and
resume from sleep.

## 10. Primary sources

- Original implementation and test fixtures: https://github.com/danielpaulus/quicktime_video_hack
- Author's technical documentation: https://github.com/danielpaulus/quicktime_video_hack/blob/main/doc/technical_documentation.md
- Windows C++ reference: https://github.com/chotgpt/quicktime_video_hack_windows
- libimobiledevice: https://github.com/libimobiledevice/libimobiledevice
- usbmuxd: https://github.com/libimobiledevice/usbmuxd
