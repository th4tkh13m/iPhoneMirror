/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Decoder for the screen and sound an iPhone sends over its developer
 * connection. Packets arrive on standard input and decoded media leaves on
 * standard output; the program opens no file, device or socket of its own.
 *
 * Linux port of tools/coredevice_decoder.c from RayrenSX/iPhoneMirror. It must
 * be linked against the FFmpeg patched by scripts/patch_coredevice_ffmpeg.py:
 * the phone changes the encoded resolution in the middle of a stream, which
 * needs the reference pictures resampled.
 *
 *   input:  "IMPK" size:u32 pts:i64 active_w:u32 active_h:u32 widths:u32
 *           heights:u32, then `size` bytes. In `active_w` the top four bits
 *           hold the interface orientation (0 unknown, 1-4). `widths` and
 *           `heights` hold the output size in the low half and the physical
 *           panel size in the high half.
 *   output: "IMCD" kind:u32 width:u32 height:u32 size:u32 pts:i64, then bytes.
 *           kind 1: NV12 video, upright; kind 0x101: the same, full range.
 *           kind 2: 48000 Hz interleaved stereo S16, width 48000, height 2.
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libavcodec/avcodec.h>
#include <libavutil/dict.h>
#include <libavutil/imgutils.h>
#include <libavutil/intreadwrite.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#define MAX_PACKET (16 * 1024 * 1024)
#define MAX_SIDE 8192
#define FULL_RANGE 0x100

typedef struct Dimensions {
    uint32_t active_w, active_h, target_w, target_h, panel_w, panel_h;
    uint32_t orientation;
} Dimensions;

typedef struct VideoOutput {
    struct SwsContext *scale;
    uint8_t *upright, *turned;
    size_t capacity;
} VideoOutput;

static int emit(uint32_t kind, uint32_t w, uint32_t h, int64_t pts,
                const uint8_t *data, uint32_t size) {
    uint8_t header[28] = {'I', 'M', 'C', 'D'};
    AV_WL32(header + 4, kind); AV_WL32(header + 8, w); AV_WL32(header + 12, h);
    AV_WL32(header + 16, size); AV_WL64(header + 20, pts);
    return fwrite(header, 1, sizeof(header), stdout) == sizeof(header) &&
           fwrite(data, 1, size, stdout) == size && fflush(stdout) == 0 ? 0 : -1;
}

/* Clockwise quarter turns for each interface orientation the phone reports. */
static unsigned quarter_turns(uint32_t orientation) {
    switch (orientation) {
    case 2: return 2;
    case 3: return 3;
    case 4: return 1;
    default: return 0;
    }
}

/* Turns a plane of `unit`-byte samples. */
static void rotate_plane(const uint8_t *source, uint8_t *target, int columns,
                         int rows, int unit, unsigned turns) {
    const int target_columns = (turns & 1) ? rows : columns;
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < columns; ++x) {
            const int dx = turns == 1 ? rows - 1 - y : turns == 2 ? columns - 1 - x : y;
            const int dy = turns == 1 ? x : turns == 2 ? rows - 1 - y : columns - 1 - x;
            memcpy(target + (size_t)(dy * target_columns + dx) * unit,
                   source + (size_t)(y * columns + x) * unit, unit);
        }
    }
}

static int output_video(AVFrame *frame, VideoOutput *output) {
    Dimensions d = {0};
    if (frame->opaque_ref && frame->opaque_ref->size == sizeof(d))
        memcpy(&d, frame->opaque_ref->data, sizeof(d));
    const AVDictionaryEntry *active_width = av_dict_get(frame->metadata, "rvra.width", NULL, 0);
    const AVDictionaryEntry *active_height = av_dict_get(frame->metadata, "rvra.height", NULL, 0);
    if (active_width && active_height) {
        d.active_w = (uint32_t)strtoul(active_width->value, NULL, 10);
        d.active_h = (uint32_t)strtoul(active_height->value, NULL, 10);
    }
    int w = d.active_w ? (int)d.active_w : frame->width;
    int h = d.active_h ? (int)d.active_h : frame->height;
    if (w < 2 || h < 2 || w > frame->width || h > frame->height ||
        w > MAX_SIDE || h > MAX_SIDE) return -1;
    int ow = d.target_w ? (int)d.target_w : w;
    int oh = d.target_h ? (int)d.target_h : h;
    if ((ow > oh) != (w > h)) { int swap = ow; ow = oh; oh = swap; }
    int pw = (int)d.panel_w, ph = (int)d.panel_h;
    if ((pw > ph) != (w > h)) { int swap = pw; pw = ph; ph = swap; }
    /* The coded canvas is padded beyond the panel. Resolution changes rescale
       the whole canvas, so every active rectangle gets the same relative crop. */
    if (pw >= 2 && ph >= 2 && frame->width >= pw && frame->height >= ph &&
        frame->width - pw < 64 && frame->height - ph < 64) {
        const int crop_w = 2 * ((w * pw + frame->width) / (2 * frame->width));
        const int crop_h = 2 * ((h * ph + frame->height) / (2 * frame->height));
        if (crop_w >= 2 && crop_h >= 2) { w = crop_w; h = crop_h; }
    }
    ow &= ~1;
    oh &= ~1;
    if (ow < 2 || oh < 2) return -1;

    const size_t bytes = (size_t)ow * oh * 3 / 2;
    if (output->capacity < bytes) {
        av_free(output->upright);
        av_free(output->turned);
        output->upright = av_malloc(bytes);
        output->turned = av_malloc(bytes);
        output->capacity = bytes;
        if (!output->upright || !output->turned) return -1;
    }
    /* Samples keep their range; only their arrangement changes. */
    const int full = frame->format == AV_PIX_FMT_YUVJ420P ||
                     frame->color_range == AVCOL_RANGE_JPEG;
    const enum AVPixelFormat format = frame->format == AV_PIX_FMT_YUVJ420P
        ? AV_PIX_FMT_YUV420P : frame->format;
    output->scale = sws_getCachedContext(output->scale, w, h, format, ow, oh,
                                         AV_PIX_FMT_NV12, SWS_BILINEAR, NULL, NULL, NULL);
    uint8_t *planes[4] = {output->upright, output->upright + (size_t)ow * oh};
    const int strides[4] = {ow, ow};
    if (!output->scale || sws_scale(output->scale, (const uint8_t *const *)frame->data,
                                    frame->linesize, 0, h, planes, strides) != oh)
        return -1;

    const uint8_t *picture = output->upright;
    const unsigned turns = quarter_turns(d.orientation);
    if (turns) {
        const size_t luma = (size_t)ow * oh;
        rotate_plane(output->upright, output->turned, ow, oh, 1, turns);
        rotate_plane(output->upright + luma, output->turned + luma, ow / 2, oh / 2, 2, turns);
        picture = output->turned;
        if (turns & 1) { int swap = ow; ow = oh; oh = swap; }
    }
    return emit(1 | (full ? FULL_RANGE : 0), ow, oh, frame->pts, picture, (uint32_t)bytes);
}

static int output_audio(AVFrame *frame) {
    SwrContext *swr = NULL;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    if (frame->sample_rate <= 0 || frame->nb_samples > 8192 ||
        swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, 48000,
                            &frame->ch_layout, frame->format, frame->sample_rate, 0, NULL) < 0 ||
        swr_init(swr) < 0) { swr_free(&swr); return -1; }
    int count = swr_get_out_samples(swr, frame->nb_samples);
    if (count <= 0 || count > 16384) { swr_free(&swr); return -1; }
    uint8_t *data = av_malloc((size_t)count * 4);
    if (!data) { swr_free(&swr); return -1; }
    const int samples = swr_convert(swr, &data, count,
        (const uint8_t **)frame->extended_data, frame->nb_samples);
    const int result = samples < 0 ? -1 : emit(2, 48000, 2, frame->pts, data, samples * 4);
    av_free(data);
    swr_free(&swr);
    return result;
}

static int valid_pair(uint32_t w, uint32_t h) {
    return !!w == !!h && w <= MAX_SIDE && h <= MAX_SIDE && w != 1 && h != 1;
}

int main(int argc, char **argv) {
    const int audio = argc == 2 && !strcmp(argv[1], "--audio");
    if (argc > 1 && !audio) return 2;
    /* A closed reader is reported by the failing write, not by a signal. */
    signal(SIGPIPE, SIG_IGN);
    av_log_set_level(AV_LOG_ERROR);
    const AVCodec *codec = avcodec_find_decoder(audio ? AV_CODEC_ID_AAC : AV_CODEC_ID_HEVC);
    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    AVPacket *packet = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    VideoOutput output = {0};
    int result = 1;
    if (!ctx || !packet || !frame) goto done;
    /* Only work within one picture may run in parallel: a resolution change
       rewrites reference pictures before the next packet is decoded. */
    ctx->thread_type = FF_THREAD_SLICE;
    ctx->thread_count = audio ? 1 : 4;
    ctx->flags |= AV_CODEC_FLAG_COPY_OPAQUE;
    ctx->pkt_timebase = (AVRational){1, 10000000};
    ctx->max_pixels = (int64_t)MAX_SIDE * MAX_SIDE;
    ctx->err_recognition = AV_EF_EXPLODE;
    if (audio) {
        /* AAC-ELD, 48 kHz stereo: the stream carries no configuration. */
        const uint8_t config[] = {0xf8, 0xe6, 0x50, 0x00};
        ctx->extradata = av_mallocz(sizeof(config) + AV_INPUT_BUFFER_PADDING_SIZE);
        if (!ctx->extradata) goto done;
        memcpy(ctx->extradata, config, sizeof(config));
        ctx->extradata_size = sizeof(config);
    }
    if (avcodec_open2(ctx, codec, NULL) < 0) goto done;
    for (;;) {
        uint8_t header[32];
        const size_t count = fread(header, 1, sizeof(header), stdin);
        const int eof = count == 0 && feof(stdin);
        if (!eof && (count != sizeof(header) || memcmp(header, "IMPK", 4))) goto done;
        av_packet_unref(packet);
        if (!eof) {
            const uint32_t size = AV_RL32(header + 4);
            Dimensions d = {
                .active_w = AV_RL32(header + 16) & UINT32_C(0x0FFFFFFF),
                .active_h = AV_RL32(header + 20),
                .target_w = AV_RL16(header + 24), .target_h = AV_RL16(header + 28),
                .panel_w = AV_RL16(header + 26), .panel_h = AV_RL16(header + 30),
                .orientation = AV_RL32(header + 16) >> 28,
            };
            if (!size || size > MAX_PACKET || d.orientation > 4 ||
                (d.active_w | d.active_h) & 1 || !valid_pair(d.active_w, d.active_h) ||
                !valid_pair(d.target_w, d.target_h) || !valid_pair(d.panel_w, d.panel_h))
                goto done;
            if (av_new_packet(packet, size) < 0 || fread(packet->data, 1, size, stdin) != size)
                goto done;
            packet->pts = packet->dts = AV_RL64(header + 8);
            packet->opaque_ref = av_buffer_alloc(sizeof(d));
            if (!packet->opaque_ref) goto done;
            memcpy(packet->opaque_ref->data, &d, sizeof(d));
            if (!audio) {
                /* The patched decoder reads each packet's active size here. */
                AVDictionary *metadata = NULL;
                av_dict_set_int(&metadata, "rvra.width", d.active_w, 0);
                av_dict_set_int(&metadata, "rvra.height", d.active_h, 0);
                size_t length = 0;
                uint8_t *packed = av_packet_pack_dictionary(metadata, &length);
                av_dict_free(&metadata);
                if (!packed || av_packet_add_side_data(packet,
                        AV_PKT_DATA_STRINGS_METADATA, packed, length) < 0) {
                    av_free(packed);
                    goto done;
                }
            }
        }
        int ret = avcodec_send_packet(ctx, eof ? NULL : packet);
        if (ret < 0 && ret != AVERROR_EOF) {
            /* A bad audio packet is skipped. Video errors end the decoder. */
            if (audio && !eof) continue;
            goto done;
        }
        while ((ret = avcodec_receive_frame(ctx, frame)) >= 0) {
            if (!audio && ((frame->flags & AV_FRAME_FLAG_CORRUPT) || frame->decode_error_flags))
                goto done;
            const int written = audio ? output_audio(frame) : output_video(frame, &output);
            av_frame_unref(frame);
            if (written < 0) goto done;
        }
        /* FFmpeg refuses the short packets the phone sends while silent. */
        if (ret != AVERROR(EAGAIN) && ret != AVERROR_EOF && !audio) goto done;
        if (eof) { result = 0; break; }
    }
done:
    sws_freeContext(output.scale);
    av_free(output.upright);
    av_free(output.turned);
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&ctx);
    return result;
}
