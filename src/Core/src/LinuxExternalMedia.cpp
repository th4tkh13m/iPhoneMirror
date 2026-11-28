// SPDX-License-Identifier: GPL-3.0-only

#include "iPhoneMirror/LinuxExternalMedia.h"

#include "Audio/LinuxPipeWireAudioRenderer.h"
#include "LinuxCaptureBridge.h"
#include "Logging.h"
#include "Media/CoreMedia.h"
#include "Media/VideoFormats.h"

#include <chrono>
#include <format>
#include <memory>
#include <mutex>

namespace {

constexpr std::uint32_t MaximumSide = 8192;
constexpr std::uint64_t MaximumAudioBytes = 192000;

std::mutex video_mutex;
std::shared_ptr<const iPhoneMirror::media::DecodedFrame> picture;

std::mutex audio_mutex;
std::unique_ptr<iPhoneMirror::audio::IAudioRenderer> speaker;
bool speaker_enabled{true};
bool speaker_failed{};

[[nodiscard]] std::int32_t result(iPhoneMirror::Result value) {
    return static_cast<std::int32_t>(value);
}

} // namespace

std::int32_t IM_CALL im_linux_external_video(const std::uint8_t* data,
    std::uint64_t size, std::uint32_t width, std::uint32_t height,
    std::int32_t full_range) {
    if (data == nullptr || width < 2 || height < 2 || width > MaximumSide ||
        height > MaximumSide || (width & 1U) != 0 || (height & 1U) != 0 ||
        size != static_cast<std::uint64_t>(width) * height * 3U / 2U) {
        return result(iPhoneMirror::Result::InvalidArgument);
    }
    try {
        auto frame = std::make_shared<iPhoneMirror::media::DecodedFrame>();
        frame->width = width;
        frame->height = height;
        frame->stride = static_cast<std::int32_t>(width);
        frame->pixel_format = iPhoneMirror::media::PixelFormat::Nv12;
        frame->color.primaries = iPhoneMirror::coremedia::ColorPrimaries::Bt709;
        frame->color.transfer = iPhoneMirror::coremedia::TransferFunction::Bt709;
        frame->color.matrix = iPhoneMirror::coremedia::MatrixCoefficients::Bt709;
        frame->color.range = full_range != 0
            ? iPhoneMirror::coremedia::ColorRange::Full
            : iPhoneMirror::coremedia::ColorRange::Limited;
        frame->received_at = std::chrono::steady_clock::now();
        frame->nv12.assign(data, data + size);
        const std::scoped_lock lock(video_mutex);
        picture = std::move(frame);
    } catch (const std::exception& error) {
        iPhoneMirror::logging::write(std::format("external_video {}", error.what()));
        return result(iPhoneMirror::Result::InternalError);
    }
    return result(iPhoneMirror::Result::Ok);
}

std::int32_t IM_CALL im_linux_external_audio(const std::uint8_t* data,
    std::uint64_t size) {
    if (data == nullptr || size == 0 || size > MaximumAudioBytes || size % 4 != 0)
        return result(iPhoneMirror::Result::InvalidArgument);
    const std::scoped_lock lock(audio_mutex);
    // One failed attempt is enough; closing allows another.
    if (speaker_failed) return result(iPhoneMirror::Result::InternalError);
    try {
        if (!speaker) {
            iPhoneMirror::coremedia::AudioStreamBasicDescription format;
            format.sample_rate = 48000;
            format.format_id = 0x6c70636d; // 'lpcm'
            format.format_flags = 0x0c;    // signed integer, packed
            format.bytes_per_packet = 4;
            format.frames_per_packet = 1;
            format.bytes_per_frame = 4;
            format.channels_per_frame = 2;
            format.bits_per_channel = 16;
            speaker = iPhoneMirror::audio::make_pipewire_audio_renderer(format,
                speaker_enabled, 1.0F);
        }
        speaker->enqueue({data, static_cast<std::size_t>(size)});
    } catch (const std::exception& error) {
        speaker_failed = true;
        iPhoneMirror::logging::write(std::format("external_audio {}", error.what()));
        return result(iPhoneMirror::Result::InternalError);
    }
    return result(iPhoneMirror::Result::Ok);
}

void IM_CALL im_linux_external_audio_enabled(std::int32_t enabled) {
    const std::scoped_lock lock(audio_mutex);
    speaker_enabled = enabled != 0;
    if (speaker) speaker->set_enabled(speaker_enabled);
}

void IM_CALL im_linux_external_close() {
    {
        const std::scoped_lock lock(video_mutex);
        picture.reset();
    }
    const std::scoped_lock lock(audio_mutex);
    if (speaker) speaker->stop();
    speaker.reset();
    speaker_failed = false;
}

namespace iPhoneMirror::linux_bridge {

std::shared_ptr<const media::DecodedFrame> external_frame() {
    const std::scoped_lock lock(video_mutex);
    return picture;
}

} // namespace iPhoneMirror::linux_bridge
