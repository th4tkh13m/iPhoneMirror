# Windows playback path for iPhone system audio

QuickTime `EAT!` packets carry 48 kHz, two-channel, 16-bit signed
little-endian, interleaved PCM. Each packet holds 1024 audio frames (4096
bytes, about 21.33 ms).

Current production path:

```text
USB EAT! / CMSampleBuffer sdat
  -> bounded PCM ring buffer (the USB thread only makes a short copy)
  -> dedicated MMCSS "Pro Audio" thread
  -> IAudioClient3 shared/event-driven
  -> default Windows multimedia playback device
```

If the default device does not accept PCM16/48 kHz/two channels directly, the
code recreates the `IAudioClient` with `AUTOCONVERTPCM | SRC_DEFAULT_QUALITY`
so that the Windows audio engine converts the sample rate, channels and
PCM/float format. An audio failure never ends the USB or video session.

The ring buffer favours low latency: at start it keeps about 3 Apple packets,
which leaves about 42 ms of jitter margin once the device endpoint is filled.
When the backlog passes the high-water mark the oldest PCM is dropped, so the
sound delay cannot grow without bound after a stall or a device switch.

The GUI's playback switch only controls the local WASAPI gain and does not
turn off the QuickTime `HPA1/EAT!` audio negotiation, so sound comes back
immediately within the same USB session after muting. Volume is a linear
0–100% PCM16 gain; changes of the switch or slider ramp over one endpoint
buffer to reduce clicks.

Measured on a real device with the default endpoint: `IAudioClient3`, a
480-frame engine period and a 1056-frame endpoint buffer; a 98-second GUI
session submitted 4,704,096 audio frames continuously with zero sustained
underruns.

On Linux the same queue policy (`Audio/PcmBufferPolicy`) feeds PipeWire; see
[LINUX_PORT.md](LINUX_PORT.md).

References:

- [Microsoft low-latency audio](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/low-latency-audio)
- [IAudioClient3::InitializeSharedAudioStream](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient3-initializesharedaudiostream)
- [WASAPI rendering a stream](https://learn.microsoft.com/en-us/windows/win32/coreaudio/rendering-a-stream)
- [Audio client stream flags](https://learn.microsoft.com/en-us/windows/win32/coreaudio/audclnt-streamflags-xxx-constants)
