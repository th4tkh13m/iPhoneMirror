// SPDX-License-Identifier: GPL-3.0-only
//
// Device-free check of the decode-to-render path. Decodes an H.264 or HEVC MP4
// through the IVideoDecoder seam, renders every frame, and reports
//
//   1. whether the GPU path matches software decoding pixel for pixel, and
//   2. the CPU time of each path when fed at the source frame rate.
//
// The renderer is opened without an exportable target: no compositor is present
// to hand the image back.

#include "Media/CoreMedia.h"
#include "Media/LinuxFFmpegVideoDecoder.h"
#include "Media/LinuxPlaceboRenderer.h"
#include "Media/VideoFormats.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/pixdesc.h>
}

#include <sys/resource.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace iPhoneMirror;

namespace {

struct Clip {
    coremedia::FormatDescription format;
    std::vector<std::vector<std::uint8_t>> samples;
    double fps{60.0};
};

// Reads length-prefixed parameter sets, advancing `offset`.
void read_sets(std::span<const std::uint8_t> record, std::size_t& offset,
    std::size_t count, std::vector<std::vector<std::uint8_t>>* sets) {
    for (std::size_t index = 0; index < count; ++index) {
        if (record.size() < offset + 2)
            throw std::runtime_error("truncated parameter set record");
        const auto length = static_cast<std::size_t>(
            (record[offset] << 8) | record[offset + 1]);
        offset += 2;
        if (record.size() < offset + length)
            throw std::runtime_error("truncated parameter set record");
        if (sets != nullptr) {
            const auto payload = record.subspan(offset, length);
            sets->emplace_back(payload.begin(), payload.end());
        }
        offset += length;
    }
}

// avcC and hvcC records, ISO/IEC 14496-15.
void parse_parameter_sets(std::span<const std::uint8_t> record, bool hevc,
    coremedia::FormatDescription& format) {
    if (!hevc) {
        if (record.size() < 7 || record[0] != 1)
            throw std::runtime_error("no avcC record");
        format.nalu_length_size = static_cast<std::uint8_t>((record[4] & 3U) + 1U);
        std::size_t offset = 6;
        read_sets(record, offset, record[5] & 0x1fU, &format.sequence_parameter_sets);
        if (offset >= record.size())
            throw std::runtime_error("no picture parameter sets");
        const std::size_t count = record[offset++];
        read_sets(record, offset, count, &format.picture_parameter_sets);
        return;
    }
    if (record.size() < 23 || record[0] != 1)
        throw std::runtime_error("no hvcC record");
    format.nalu_length_size = static_cast<std::uint8_t>((record[21] & 3U) + 1U);
    std::size_t offset = 23;
    for (unsigned array = 0; array < record[22]; ++array) {
        if (record.size() < offset + 3)
            throw std::runtime_error("truncated hvcC array");
        const unsigned type = record[offset] & 0x3fU;
        const auto count = static_cast<std::size_t>(
            (record[offset + 1] << 8) | record[offset + 2]);
        offset += 3;
        auto* sets = type == 32 ? &format.video_parameter_sets
            : type == 33 ? &format.sequence_parameter_sets
            : type == 34 ? &format.picture_parameter_sets
                         : nullptr;
        read_sets(record, offset, count, sets);
    }
}

[[nodiscard]] Clip load(const char* path) {
    AVFormatContext* raw{};
    if (avformat_open_input(&raw, path, nullptr, nullptr) < 0)
        throw std::runtime_error("cannot open the input");
    std::unique_ptr<AVFormatContext, void (*)(AVFormatContext*)> container(raw,
        [](AVFormatContext* value) { avformat_close_input(&value); });
    if (avformat_find_stream_info(raw, nullptr) < 0)
        throw std::runtime_error("cannot read stream info");
    const int index = av_find_best_stream(raw, AVMEDIA_TYPE_VIDEO, -1, -1,
        nullptr, 0);
    if (index < 0) throw std::runtime_error("no video stream");
    const auto& stream = *raw->streams[index];
    const auto& parameters = *stream.codecpar;
    const bool hevc = parameters.codec_id == AV_CODEC_ID_HEVC;
    if (!hevc && parameters.codec_id != AV_CODEC_ID_H264)
        throw std::runtime_error("only H.264 and HEVC are supported");

    Clip clip;
    clip.format.media_type = 0x76696465U;
    clip.format.codec = hevc ? 0x68766331U : 0x61766331U;
    clip.format.width = static_cast<std::uint32_t>(parameters.width);
    clip.format.height = static_cast<std::uint32_t>(parameters.height);
    if (const auto* pixel = av_pix_fmt_desc_get(
            static_cast<AVPixelFormat>(parameters.format));
        pixel != nullptr && pixel->nb_components > 1) {
        clip.format.bit_depth_luma = static_cast<std::uint8_t>(pixel->comp[0].depth);
        clip.format.bit_depth_chroma = static_cast<std::uint8_t>(pixel->comp[1].depth);
    }
    parse_parameter_sets(std::span(parameters.extradata,
        static_cast<std::size_t>(parameters.extradata_size)), hevc, clip.format);
    if (stream.avg_frame_rate.num > 0 && stream.avg_frame_rate.den > 0)
        clip.fps = av_q2d(stream.avg_frame_rate);

    std::unique_ptr<AVPacket, void (*)(AVPacket*)> packet(av_packet_alloc(),
        [](AVPacket* value) { av_packet_free(&value); });
    while (packet && av_read_frame(raw, packet.get()) >= 0) {
        if (packet->stream_index == index && packet->size > 0)
            clip.samples.emplace_back(packet->data, packet->data + packet->size);
        av_packet_unref(packet.get());
    }
    if (clip.samples.empty()) throw std::runtime_error("the input has no samples");
    return clip;
}

enum class Path { Software, HardwareDownload, ZeroCopy };

[[nodiscard]] double cpu_seconds() {
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    const auto seconds = [](const timeval& value) {
        return static_cast<double>(value.tv_sec) +
            static_cast<double>(value.tv_usec) / 1e6;
    };
    return seconds(usage.ru_utime) + seconds(usage.ru_stime);
}

struct Result {
    std::size_t frames{};
    std::size_t zero_copy_frames{};
    double wall_seconds{};
    double cpu_seconds{};
    std::string decoder;
    std::vector<std::vector<std::uint8_t>> pictures;
};

// capture_every == 0 measures speed; otherwise every Nth frame is read back.
[[nodiscard]] Result run(const Clip& clip, Path path, std::size_t capture_every,
    bool paced) {
    auto renderer = media::make_placebo_preview_renderer(clip.format.width,
        clip.format.height, nullptr, false);
    auto decoder = media::make_ffmpeg_video_decoder(path == Path::Software
        ? media::DecoderPreference::SoftwareCompatible
        : media::DecoderPreference::HardwarePreferred);
    decoder->configure(clip.format, static_cast<std::uint32_t>(clip.fps + 0.5), 1);

    Result result;
    std::vector<std::uint8_t> picture(static_cast<std::size_t>(
        renderer->target_width()) * renderer->target_height() * 4U);
    const auto consume = [&](std::vector<media::DecodedFrame> frames) {
        for (auto& frame : frames) {
            if (path == Path::HardwareDownload && frame.gpu_frame) {
                if (!media::detail::materialize_gpu_frame(frame))
                    throw std::runtime_error("cannot download a GPU frame");
                frame.gpu_frame.reset();
            }
            if (!renderer->present(frame))
                throw std::runtime_error(std::string(renderer->last_error()));
            if (renderer->zero_copy()) ++result.zero_copy_frames;
            if (capture_every != 0 && result.frames % capture_every == 0) {
                if (!renderer->read_back_rgba(picture))
                    throw std::runtime_error(std::string(renderer->last_error()));
                result.pictures.push_back(picture);
            }
            ++result.frames;
        }
    };

    const auto cpu_before = cpu_seconds();
    const auto started = std::chrono::steady_clock::now();
    for (std::size_t index = 0; index < clip.samples.size(); ++index) {
        if (paced) {
            std::this_thread::sleep_until(started +
                std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<double>(
                        static_cast<double>(index) / clip.fps)));
        }
        consume(decoder->decode(clip.samples[index],
            static_cast<std::int64_t>(index) * 166667, 166667));
    }
    consume(decoder->drain());
    // A final readback waits for the GPU, so wall time covers all the work.
    if (!renderer->read_back_rgba(picture))
        throw std::runtime_error(std::string(renderer->last_error()));
    result.wall_seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - started).count();
    result.cpu_seconds = cpu_seconds() - cpu_before;
    result.decoder = std::string(decoder->selected_decoder_name());
    std::printf("device                : %.*s\n",
        static_cast<int>(renderer->device_name().size()),
        renderer->device_name().data());
    return result;
}

// Pixels this close to the picture edge are reported separately: a decoder
// surface is padded beyond the visible size, and chroma filtering of a mapped
// surface can read that padding where an upload clamps to the last pixel.
constexpr std::size_t Border = 2;

// Returns false when the pictures differ by more than rounding.
[[nodiscard]] bool compare(const char* label, const Result& reference,
    const Result& candidate, std::size_t width, std::size_t height) {
    if (reference.frames != candidate.frames ||
        reference.pictures.size() != candidate.pictures.size()) {
        std::printf("%-22s: FAIL frame count %zu vs %zu\n", label,
            candidate.frames, reference.frames);
        return false;
    }
    double total{};
    std::uint64_t count{};
    int worst{};
    int border_worst{};
    for (std::size_t index = 0; index < reference.pictures.size(); ++index) {
        const auto& left = reference.pictures[index];
        const auto& right = candidate.pictures[index];
        for (std::size_t byte = 0; byte < left.size(); ++byte) {
            const int difference = std::abs(
                static_cast<int>(left[byte]) - static_cast<int>(right[byte]));
            total += difference;
            const std::size_t x = (byte / 4U) % width;
            const std::size_t y = (byte / 4U) / width;
            const bool border = x < Border || y < Border ||
                x >= width - Border || y >= height - Border;
            auto& peak = border ? border_worst : worst;
            peak = std::max(peak, difference);
        }
        count += left.size();
    }
    const double mean = count == 0 ? 0.0 : total / static_cast<double>(count);
    // Both paths dither, so allow a couple of code values.
    const bool passed = count != 0 && mean < 1.0 && worst <= 8;
    std::printf("%-22s: %s compared=%zu mean=%.4f worst=%d border_worst=%d\n",
        label, passed ? "PASS" : "FAIL", reference.pictures.size(), mean, worst,
        border_worst);
    return passed;
}

void report(const char* label, const Result& result) {
    std::printf("%-22s: frames=%zu zero_copy=%zu wall=%.3fs cpu=%.3fs "
                "cpu/frame=%.3fms core=%.1f%%\n", label, result.frames,
        result.zero_copy_frames, result.wall_seconds, result.cpu_seconds,
        1000.0 * result.cpu_seconds / static_cast<double>(result.frames),
        100.0 * result.cpu_seconds / result.wall_seconds);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: iPhoneMirror.Linux.PipelineProbe <input.mp4>\n");
        return 2;
    }
    try {
        const auto clip = load(argv[1]);
        std::printf("input                 : %ux%u %.2f fps %zu samples\n",
            clip.format.width, clip.format.height, clip.fps, clip.samples.size());

        const auto software = run(clip, Path::Software, 30, false);
        const auto shared = run(clip, Path::ZeroCopy, 30, false);
        std::printf("hardware decoder      : %s\n", shared.decoder.c_str());
        // Downloading first separates the decoder from the render path.
        const auto downloaded = run(clip, Path::HardwareDownload, 30, false);
        bool passed = compare("download vs software", software, downloaded,
            clip.format.width, clip.format.height);
        passed = compare("zero-copy vs download", downloaded, shared,
            clip.format.width, clip.format.height) && passed;
        if (shared.zero_copy_frames != shared.frames) {
            std::printf("zero-copy             : FAIL %zu of %zu frames\n",
                shared.zero_copy_frames, shared.frames);
            passed = false;
        }

        report("max speed zero-copy", run(clip, Path::ZeroCopy, 0, false));
        report("paced software", run(clip, Path::Software, 0, true));
        report("paced hw download", run(clip, Path::HardwareDownload, 0, true));
        report("paced zero-copy", run(clip, Path::ZeroCopy, 0, true));
        return passed ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "failed: %s\n", error.what());
        return 1;
    }
}
