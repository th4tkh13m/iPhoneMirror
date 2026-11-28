<!-- SPDX-License-Identifier: GPL-3.0-only -->

# Vulkan Video zero-copy path

## Goal

Keep decoded frames on the GPU from decoding to presentation:

```
USB -> Vulkan Video decode -> libplacebo render -> exported image -> window
```

Before this change every hardware frame was downloaded to system memory,
converted with libswscale and uploaded again.

## Design

| Piece | Role |
|---|---|
| `Media/LinuxVulkanDevice` | One FFmpeg-created `VkDevice` shared by decoder and renderer, selectable by device UUID |
| `Media/LinuxFFmpegVideoDecoder` | Tries Vulkan, then VAAPI, then software. Vulkan frames are published as `DecodedFrame::gpu_frame` |
| `Media/LinuxSharedGpuFrame` | Owns the `AVFrame` reference; downloads pixels only when a CPU consumer asks |
| `Media/LinuxPlaceboRenderer` | Imports the shared device and maps Vulkan frames directly; downloads if the frame is on another device |
| `Media/PlaceboAvGlue.c` | Compiles libplacebo's FFmpeg helpers as C |

`IPHONEMIRROR_HWDECODE=vulkan|vaapi|none` restricts the hardware path.

## Known limitations

- Protected-content detection reads CPU pixels, so on Linux one GPU frame is
  downloaded about four times a second for it.
- A Vulkan hardware decoder that fails after opening falls back to software, not
  to VAAPI.
- In the outermost 2 pixels a mapped surface can differ from an uploaded one (up
  to 18/255 observed), consistent with chroma filtering reading surface padding.
  The location was inspected on one H.264 frame; right edge only.
- Chroma siting is pinned to centre, as the upload path and Windows preview do,
  although H.264 streams commonly declare left siting.

## Steps

1. [x] Baseline: unchanged port builds and its tests pass.
2. [x] Shared device, decoder output, renderer import.
3. [x] Device-free verification (below).
4. [x] Real-device capture (needs a Valeria-aware `usbmuxd` and the udev rule).
5. [x] Qt 6 window, including zero-copy together with an exported target; see
   [LINUX_APP.md](LINUX_APP.md).

## Verification

One machine, synthetic clips:
H.264, HEVC and 10-bit HEVC at 1206x2622, H.264 at 2360x1640, and full-range
H.264 at 1170x2532, all 60 fps without B-frames.

```sh
./build/linux/src/Core/iPhoneMirror.Linux.PipelineProbe clip.mp4
```

All five pass: every frame is zero-copy, and away from the 2 pixel border the
sampled frames differ from the download path by at most 5/255 (mean below 0.2).
The download path differs from software decoding by at most 1/255.

CPU use of one core, paced at 60 fps, decode plus render, no window
(1206x2622 clips):

| Clip | Software decode | Vulkan decode + download | Zero-copy |
|---|---|---|---|
| H.264 | 44-47% | 21-23% | 8-10% |
| HEVC | 97-104% | 21-23% | 7-9% |
| HEVC 10-bit | 109-111% | 35-37% | 7-9% |

Latency was not measured. Synchronization was not checked with the Vulkan
validation layers.

### Real device

One iPhone, `usbmuxd` 3ded00c, one 15 s headless capture: 870 video
frames (H.264 High, full range, no B-frames) with no failed writes and
no software decode errors. The audio stream was received but entirely silent;
whether anything was playing was not established.

The recording replayed through the pipeline probe at 60 fps: all 870 frames
zero-copy, sampled frames within 2/255 of the download path. CPU use of one core
was about 49% software, 24-26% download and 7-8% zero-copy. This is a replay;
the live window figures are below.

Live in the window, one 150 s run: about 60 fps decoded, 96% of decoded frames
presented, every presented frame zero-copy, about 13% of one CPU core for the
whole process, stable memory, thread and descriptor counts.

## Related fix

The software path rescaled full-range (`yuvj420p`) frames to limited range while
still tagging them full range. Samples are now passed through unchanged.
