# OBS output and recording

## Available now: a clean preview window

The app provides a detached preview window whose title is always
`iPhoneMirror OBS Preview`. The window holds only the DirectComposition/D3D11
picture, with no device list, buttons or status overlays, which makes it a good
"Window Capture" source in OBS. It has no system title bar, its size is locked
to the real source resolution, and dragging its edges keeps the aspect ratio.

When the detached window opens, the native renderer moves from the main window
to it; when it closes, rendering returns to the main window automatically. This
single render target is deliberate: it avoids uploading and presenting the same
frame twice.

OBS setup:

1. Sources → add "Window Capture";
2. Choose `[iPhoneMirror.exe]: iPhoneMirror OBS Preview`;
3. Prefer the Windows Graphics Capture method (OBS usually shows it as
   "Windows 10 (1903 and up)"); it reliably captures flip-model
   DirectComposition top-level windows, transparent rounded corners included;
4. In the OBS preview, use "Transform → Fit to screen" on the source;
5. On laptops with several GPUs, run OBS and iPhoneMirror on the same GPU.

## Getting the audio into OBS

iPhone PCM is played by iPhoneMirror's WASAPI output. OBS 30.1 and later can
turn on "Capture Audio (BETA)" directly in the Window Capture properties. You
can also add a separate "Application Audio Capture (BETA)" source matching the
`iPhoneMirror.exe` process.

If OBS's "Desktop Audio" is also on, do not add the same output device again,
or you will hear an echo or doubled volume. For complete isolation, route the
app's output device to a virtual audio cable and add an "Audio Input Capture"
for that device in OBS.

Official references:

- [OBS Application Audio Capture Guide](https://obsproject.com/kb/application-audio-capture-guide)
- [OBS Sources Guide](https://obsproject.com/kb/sources-guide)
- [OBS GPU Selection Guide](https://obsproject.com/kb/gpu-selection-guide)

## Screenshots

`ScreenshotService` reads Core's latest BGRA frame directly and writes a PNG
instead of capturing the window, so the image never includes borders or UI and
is not affected by window scaling:

```csharp
var path = ScreenshotService.CreateDefaultPath();
ScreenshotService.CapturePng(_core.GetLatestVideoFrame, path);
```

## Built-in recording, streaming and virtual camera

The "Recording and streaming" window feeds the current session's mirrored
frames into the FFmpeg 8 runtime shipped with the app, producing MP4, RTMP, SRT
or WebRTC/WHIP output. The output size is fixed; when the picture rotates
between portrait and landscape the aspect ratio is kept with black bars, and on
stop the app waits for FFmpeg to finish the file or network output. The virtual
camera uses the Windows 11 Media Foundation software camera API; installing the
media source the first time needs administrator rights, after which an ordinary
user session starts it.

Recording, streaming and the virtual camera all default to the current
preview's real output resolution. While the output settings window is open, a
change of preview orientation or size updates the controls still at their
defaults, but never overrides a size the user chose.

The record button starts writing to the app's temporary folder immediately;
only after "Stop output" is clicked and the MP4 index is written does the app
ask for a location and file name. Cancelling the save does not delete the
recording: it can still be saved the next time the window opens or after the
app restarts. When mirrored PCM is available it is encoded as AAC (stereo Opus
for WHIP); when audio is not yet available, video-only output still starts
immediately rather than holding up the recording. The virtual camera outputs
video only; for sound in OBS keep using "Application Audio Capture" with
`iPhoneMirror.exe`. The detached preview window remains the stable fallback
that needs no extra components.

The local protocol and device test page lives in `tools/srs-lab`. Run
`tools/srs-lab/Start-SrsLab.ps1`, then open `http://127.0.0.1:8090` to check
RTMP, SRT, WHIP/WHEP and `iPhoneMirror Virtual Camera`. The script prefers SRS
in Docker; when Docker is unavailable it downloads and verifies the MediaMTX
Windows backend. The page shows the real publish address for the backend in
use.

On Linux these outputs are not available yet; see
[LINUX_PORT.md](LINUX_PORT.md).
