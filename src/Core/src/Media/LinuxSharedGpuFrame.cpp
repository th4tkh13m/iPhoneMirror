// SPDX-License-Identifier: GPL-3.0-only
//
// The Linux side of DecodedFrame::gpu_frame. shared_handle is an AVFrame* that
// owns one reference to a decoder surface (currently Vulkan Video only).
//
// Its own translation unit rather than a few lines in the platform factory file,
// because every target that links VideoFrameCopy.cpp needs these symbols while
// only the library needs the decoder and renderer factories. Folding them
// together would drag PipeWire into tools that never play a sample.

#include "Media/VideoFormats.h"

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixfmt.h>
}

#include <cstddef>
#include <cstring>

namespace iPhoneMirror::media {

DecodedFrame::SharedGpuFrame::~SharedGpuFrame() {
    auto* frame = static_cast<AVFrame*>(shared_handle);
    av_frame_free(&frame);
}

namespace detail {

// Downloads a GPU frame into the tightly packed semi-planar buffer, for CPU-only
// consumers such as screenshots. The preview never needs this.
bool materialize_gpu_frame(DecodedFrame& frame) noexcept {
    if (!frame.nv12.empty()) return true;
    if (!frame.gpu_frame || frame.gpu_frame->shared_handle == nullptr)
        return false;
    const auto size = checked_video_buffer_size(frame.width, frame.height,
        frame.pixel_format);
    if (!size) return false;

    AVFrame* software = av_frame_alloc();
    if (software == nullptr) return false;
    const auto expected = frame.pixel_format == PixelFormat::P010
        ? AV_PIX_FMT_P010 : AV_PIX_FMT_NV12;
    software->format = expected;
    bool success = av_hwframe_transfer_data(software,
        static_cast<const AVFrame*>(frame.gpu_frame->shared_handle), 0) >= 0 &&
        software->format == expected &&
        software->width >= static_cast<int>(frame.width) &&
        software->height >= static_cast<int>(frame.height);
    if (success) {
        try {
            frame.nv12.resize(*size);
        } catch (...) {
            success = false;
        }
    }
    if (success) {
        const std::size_t row_bytes = static_cast<std::size_t>(frame.width) *
            (frame.pixel_format == PixelFormat::P010 ? 2U : 1U);
        auto* output = frame.nv12.data();
        for (int plane = 0; plane < 2; ++plane) {
            const auto rows = plane == 0 ? frame.height : frame.height / 2U;
            for (std::uint32_t row = 0; row < rows; ++row) {
                std::memcpy(output, software->data[plane] +
                    static_cast<std::ptrdiff_t>(row) * software->linesize[plane],
                    row_bytes);
                output += row_bytes;
            }
        }
        frame.stride = static_cast<std::int32_t>(row_bytes);
    }
    av_frame_free(&software);
    return success;
}

} // namespace detail

} // namespace iPhoneMirror::media
