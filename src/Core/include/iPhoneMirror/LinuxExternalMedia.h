// SPDX-License-Identifier: GPL-3.0-only
//
// Linux-only exports for media decoded outside Core, as it is when mirroring
// over Wi-Fi. The picture takes the capture session's place in the preview.

#pragma once

#include "iPhoneMirror/CoreApi.h"

#include <cstdint>

// Publishes a tightly packed BT.709 NV12 picture with even sides as the newest
// frame. The data is copied. Safe to call from any thread.
IM_API std::int32_t IM_CALL im_linux_external_video(const std::uint8_t* data,
    std::uint64_t size, std::uint32_t width, std::uint32_t height,
    std::int32_t full_range);

// Plays 48000 Hz interleaved stereo signed 16-bit sound.
IM_API std::int32_t IM_CALL im_linux_external_audio(const std::uint8_t* data,
    std::uint64_t size);

IM_API void IM_CALL im_linux_external_audio_enabled(std::int32_t enabled);

// Forgets the picture and closes the sound output.
IM_API void IM_CALL im_linux_external_close();
