# H.264 decoding and GUI display compared

## Reference projects

### `danielpaulus/quicktime_video_hack`

This project's core responsibility is the USB/QuickTime/CoreMedia protocol; it
does no GUI work on the protocol thread. A `FEED` packet is parsed into a
`CMSampleBuffer` and handed to a `CmSampleBufConsumer`, after which `ASYN NEED`
is sent immediately so the device keeps sending the next frame. Display is
handled by a GStreamer adapter: the macOS example uses `vtdec` hardware
decoding and the Linux example uses `avdec_h264` software decoding. Its key
design is therefore that protocol reception, consumption/decoding and rendering
are decoupled by a pipeline and queues, rather than a full RGB conversion
happening on the USB read thread.

### `chotgpt/quicktime_video_hack_windows`

The Windows reference project's test decoder calls FFmpeg:

1. `avcodec_find_decoder(AV_CODEC_ID_H264)` creates a software H.264 decoder;
2. AVCC length prefixes are converted to Annex-B;
3. after `avcodec_send_packet` it loops over `avcodec_receive_frame`;
4. the input callback only caches the latest `AVFrame`, replacing older ones;
5. a separate Qt thread takes the latest frame every `1000 / 60` ms, converts
   it to RGB with `sws_scale`, builds a `QImage` and hands it to a Qt widget.

That project's low latency comes from "keep only the latest frame" and "a
separate display thread", not from hardware decoding. Its Qt preview is a
`QImage` drawn by a custom QWidget; the code has no D3D11 hardware path.

## Binary evidence from i4 AirPlayer on this machine

In `C:\Program Files\i4AirPlayer` on this machine:

- `i4AirPlayer.exe` / `libmediacore_2.dll` use `avcodec-61.dll`,
  `avutil-59.dll` and `swscale-8.dll`;
- they import `avcodec_get_hw_config`, `av_hwdevice_ctx_create` and
  `av_hwframe_transfer_data`;
- they import `d3d11.dll!D3D11CreateDevice`;
- `libmediacore_2.dll` exports `StreamCapture_SetD3D11HWDeviceCtxCreate` and
  `StreamCapture_TryGrabFrame`;
- the binary strings include `D3D11`, `PS_NV12.hlsl`, `PS_NV12`, `DXVA2`,
  `gpuSchedule` and `render texture`.

These symbols indicate that its typical path is:

```text
H264 -> FFmpeg AVCodec/D3D11VA -> D3D11 NV12 texture
     -> GPU shader NV12/YUV -> RGB -> swap-chain/Qt widget
```

`av_hwframe_transfer_data` is most likely used only to read GPU frames back to
the CPU for recording, screenshots or virtual camera output; the preview itself
needs no per-frame CPU BGRA copy. `libvirtualcam.dll` also shows that it has a
separate virtual camera output path.

## Confirmed problems in this project (at the time)

USB and the protocol were not the main bottleneck: real-device logs showed
1206×2622 at about 58.7 FPS with 48 kHz stereo, `sample_count=1`, and a stable
USB backend.

The Media Foundation log showed:

```text
mf_decoder selected=MSH264DecoderMFT
h264_acceleration_hr=0x80070057
```

That is, the MFT did not accept the hardware acceleration setting and actually
decoded in software. Large H.264 samples (about 400–520 KB) caused 54–63 ms
decode spikes, while the native code also converted NV12→BGRA pixel by pixel
and then copied about 8–12 MB of image into a WPF `WriteableBitmap`. The FPS in
the status bar counted frames received by the protocol, and `latency_ms` was
only the last decode call, not the real presentation latency.

In addition, the old Media Foundation code took only one output and returned
when `ProcessInput` returned `MF_E_NOTACCEPTING`, which could drop the input
sample that had not yet been resubmitted. That logic has been fixed: it first
drains every available output, then retries the same input; each call also
loops until the current output queue is empty and keeps only the latest frame,
matching the Windows reference project.

## The right path forward

1. Keep the current protocol and device backends;
2. Keep the bounded "latest frame" queue so the USB thread never backs up;
3. Add an FFmpeg D3D11VA decoder (loading the FFmpeg DLLs dynamically or
   bringing in a redistributable FFmpeg build);
4. Render directly from D3D11 NV12 two-plane textures with a shader, so the
   preview no longer goes through CPU BGRA;
5. Read GPU→CPU back only when recording or the OBS virtual camera needs it;
6. Measure `capture timestamp → decoded timestamp → submitted timestamp →
   rendered timestamp` separately, replacing the "protocol FPS / single
   decode_ms" metrics.

The D3D11 path has since landed; see [D3D11_RENDERING.md](D3D11_RENDERING.md).

## Sources

- <https://github.com/danielpaulus/quicktime_video_hack>
- <https://github.com/danielpaulus/quicktime_video_hack/blob/main/doc/technical_documentation.md>
- <https://github.com/chotgpt/quicktime_video_hack_windows>
- <https://github.com/chotgpt/quicktime_video_hack_windows/blob/main/qt_ios_line_cast_screen/src/H264Decoder.cpp>
