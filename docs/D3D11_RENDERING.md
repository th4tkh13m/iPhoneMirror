# Low-latency decode and display path on Windows

## Conclusion

Every public implementation splits USB reception, H.264 decoding and display
into separate stages. High-performance implementations do not turn each frame
into BGRA/RGB and hand it to WPF/QImage; they let the system decoder and a GPU
sink consume the video frames directly.

This project's current production path:

```text
QuickTime USB FEED
  -> AVCC to Annex-B
  -> bounded compressed-packet FIFO / dedicated Media Foundation decode thread
  -> MF_MT_VIDEO_NO_FRAME_ORDERING (real-time ordered stream)
  -> decoded-frame mailbox (skips to the newest complete frame when more than 2 are queued)
  -> D3D11 Y/UV textures + pixel shader
  -> main window: HwndHost flip-model swapchain
  -> detached windows: DirectComposition premultiplied-alpha swapchain
  -> Present(vsync)
```

WPF no longer calls `im_copy_latest_video_frame_scaled` for every frame, and no
longer creates or updates a `WriteableBitmap`.

Detached windows use `WS_EX_NOREDIRECTIONBITMAP` and
`CreateSwapChainForComposition`. The pixel shader applies a continuous
rounded-corner coverage from the 1:1 Screen mask of Apple's official iPhone 17
Pro Product Bezel (`R = 0.1784 × short side`, `n = 2.36`) and outputs
premultiplied alpha. The transparent edges are therefore composited by DWM
rather than clipped with a 1-bit `SetWindowRgn`.

## Local render resolution cap

The GUI's native/1080p/720p/540p options are Windows render caps; they do not
change the QuickTime, USB H.264 transport or Media Foundation decode size. The
long and short sides follow the phone's rotation: for example, a 1206×2622
portrait source is capped at about 442×960 at the 540p setting.

- When the HWND's real display area is smaller than the chosen cap, rendering
  stays a single `NV12 → SwapChain` pass, avoiding a second resample;
- When full screen or the OBS window exceeds the cap, the frame is first
  rendered into a capped BGRA GPU texture, then scaled linearly into the
  SwapChain;
- The intermediate texture is created only on the D3D worker thread, and the
  size cap is synchronised through one 64-bit atomic;
- Every RTV/SRV role switch unbinds explicitly, avoiding implicit D3D11
  resource hazards.

The setting therefore reduces pixel shading and video memory bandwidth for
large windows, but does not reduce USB bandwidth or H.264 decode load, nor
change the original decoded frames that screenshots read.

## Real-device data (iPhone18,3 / iOS 26.5.2)

- QuickTime input: about 58.5 fps.
- MFT output before the fix: 255 / 451, about 33.0 fps.
- MFT output after the fix: 452 / 466, about 56.8 fps.
- Standalone D3D11 real-device test: the MFT output 330 frames and the
  swapchain presented 317, about 57–58 fps in the streaming phase.
- Resolution: 1206 x 2622; NV12 stride 1216.
- The MFT allocates a height of 2624, of which 2622 are visible. The UV plane
  must be located by the allocated height.
- With needless frame ordering disabled, the input and output PTS of MFT frames
  120/240/360/480 are identical frame for frame; the periodic lag of about 14
  frames (about 233 ms) is gone.
- The fixed GUI measured about 59–60 presents per second, with typically 5–19 ms
  from USB reception to frame selection.
- 540p/24 fps GUI regression: main window single pass at 326×709; OBS window
  two passes at 442×960; 24.00 fps at frame 300 and 23.85 fps at frame 600,
  with no D3D11 resource errors.

## Key fixes

1. `MediaFoundationH264Decoder::decode` returns every MFT output available at
   once rather than only the last frame.
2. Compressed H.264 input is strictly FIFO, while decoded pictures use a
   low-latency mailbox; only stale, fully decoded pictures may be skipped, never
   arbitrary compressed P frames.
3. During capture the GUI only reads the capture status and no longer
   enumerates Apple/USB/libusb devices.
4. Hot-path logging is sampled and flushed by a background thread about every
   200 ms; the GUI stops polling the log file while its log panel is collapsed.
5. The CPU fallback computes the UV offset from the NV12 allocated height.
6. The swapchain limits queuing with
   `IDXGIDevice1::SetMaximumFrameLatency(1)`. A frame-latency waitable handle
   was tried, but on a WPF `HwndHost` child window it was measured to wake
   after about 78 ms, so it was removed.

## Next stage: true zero-copy hardware decoding

The current D3D11 renderer removed the WPF bottleneck, but Media Foundation
still outputs NV12 in system memory. The final path should have the decoder,
VideoProcessor and swapchain share one D3D11 device:

```text
MFT_MESSAGE_SET_D3D_MANAGER
  -> IMFDXGIBuffer::GetResource / GetSubresourceIndex
  -> ID3D11VideoProcessor::VideoProcessorBlt
  -> flip-model HWND swapchain
```

That path must not call `ConvertToContiguousBuffer`, `Lock`, `nv12.assign` or
`Marshal.Copy`.

The Linux counterpart, Vulkan Video decoding sampled directly by libplacebo, is
described in [LINUX_VULKAN_VIDEO.md](LINUX_VULKAN_VIDEO.md).

## References

- [quicktime_video_hack GStreamer adapter](https://github.com/danielpaulus/quicktime_video_hack/blob/main/screencapture/gstadapter/gst_adapter.go#L222)
- [quicktime_video_hack macOS hardware pipeline](https://github.com/danielpaulus/quicktime_video_hack/blob/main/screencapture/gstadapter/gst_pipeline_builder_mac.go#L15)
- [Microsoft: Supporting Direct3D 11 Video Decoding in Media Foundation](https://learn.microsoft.com/en-us/windows/win32/medfound/supporting-direct3d-11-video-decoding-in-media-foundation)
- [Microsoft: IMFDXGIBuffer::GetResource](https://learn.microsoft.com/en-us/windows/win32/api/mfobjects/nf-mfobjects-imfdxgibuffer-getresource)
- [Microsoft: IMFDXGIBuffer::GetSubresourceIndex](https://learn.microsoft.com/en-us/windows/win32/api/mfobjects/nf-mfobjects-imfdxgibuffer-getsubresourceindex)
- [Microsoft: DXGI flip model](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/for-best-performance--use-dxgi-flip-model)
- [Chromium DXVA decoder](https://chromium.googlesource.com/chromium/src/+/ac910b82aa3017c2a5fbf28fca211045c0e72f2a/media/gpu/windows/dxva_video_decode_accelerator_win.cc)
