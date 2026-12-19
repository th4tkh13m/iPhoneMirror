// SPDX-License-Identifier: GPL-3.0-only
//
// libplacebo implementation of the Linux preview renderer.
//
// The frame arrives as the tightly packed semi-planar buffer the decoder seam
// promises, so both planes are uploaded as separate textures and described to
// libplacebo through pl_frame's plane/component model. Handing libplacebo the
// colour description from the frame rather than letting it guess is the whole
// point of carrying VideoColorDescription this far: the same metadata drives the
// GPU path here and the CPU path in VideoFrameCopy.cpp, so the two can be
// compared against each other.

#include "Media/LinuxPlaceboRenderer.h"

#include "Media/LinuxVulkanDevice.h"

extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vulkan.h>
#include <libplacebo/renderer.h>
#include <libplacebo/vulkan.h>
#define PL_LIBAV_IMPLEMENTATION 0
#include <libplacebo/utils/libav.h>
}

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <format>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace iPhoneMirror::media {

namespace {

// The layout the importer expects to find the image in. TRANSFER_SRC_OPTIMAL is
// what the S3 spike established works with Avalonia's importer.
constexpr VkImageLayout SharedLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

// One queue family the shared FFmpeg device created queues in.
struct SharedQueueFamily {
    std::uint32_t index = 0;
    std::uint32_t count = 0;
    VkQueueFlags flags = 0;
};

// FFmpeg 7.1 (libavutil 59.34) describes the device's queues as a list of
// families with their capabilities. Older releases, such as the FFmpeg 6.1 that
// Ubuntu 24.04 and Debian 13 ship, expose one field per role instead; the role
// implies the capabilities the family was chosen for. The context type is a
// template parameter so that only the branch matching the installed headers is
// instantiated.
template <typename Context>
[[nodiscard]] std::vector<SharedQueueFamily> queue_families(const Context& vulkan) {
    std::vector<SharedQueueFamily> families;
    if constexpr (requires { vulkan.nb_qf; vulkan.qf[0].idx; }) {
        for (int index = 0; index < vulkan.nb_qf; ++index) {
            const auto& family = vulkan.qf[index];
            families.push_back({static_cast<std::uint32_t>(family.idx),
                static_cast<std::uint32_t>(family.num),
                static_cast<VkQueueFlags>(family.flags)});
        }
    } else {
        const auto add = [&families](int index, int count, VkQueueFlags flags) {
            if (index < 0 || count <= 0) return;
            families.push_back({static_cast<std::uint32_t>(index),
                static_cast<std::uint32_t>(count), flags});
        };
        add(vulkan.queue_family_index, vulkan.nb_graphics_queues,
            VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT);
        add(vulkan.queue_family_comp_index, vulkan.nb_comp_queues,
            VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT);
        add(vulkan.queue_family_tx_index, vulkan.nb_tx_queues,
            VK_QUEUE_TRANSFER_BIT);
    }
    return families;
}

// libplacebo 7 lets the importer pass the queue creation flags; libplacebo 6
// has no such field and assumes none were used.
template <typename Queue, typename Context>
void set_queue_flags(Queue& queue, const Context& vulkan) noexcept {
    if constexpr (requires { queue.flags = vulkan.queue_flags; })
        queue.flags = vulkan.queue_flags;
}

[[nodiscard]] pl_color_primaries map_primaries(
    coremedia::ColorPrimaries value) noexcept {
    switch (value) {
    case coremedia::ColorPrimaries::Bt709: return PL_COLOR_PRIM_BT_709;
    case coremedia::ColorPrimaries::Bt2020: return PL_COLOR_PRIM_BT_2020;
    case coremedia::ColorPrimaries::DisplayP3: return PL_COLOR_PRIM_DISPLAY_P3;
    case coremedia::ColorPrimaries::Unspecified: break;
    }
    return PL_COLOR_PRIM_UNKNOWN;
}

[[nodiscard]] pl_color_transfer map_transfer(
    coremedia::TransferFunction value) noexcept {
    switch (value) {
    case coremedia::TransferFunction::Bt709: return PL_COLOR_TRC_BT_1886;
    case coremedia::TransferFunction::Srgb: return PL_COLOR_TRC_SRGB;
    case coremedia::TransferFunction::Pq: return PL_COLOR_TRC_PQ;
    case coremedia::TransferFunction::Hlg: return PL_COLOR_TRC_HLG;
    case coremedia::TransferFunction::Unspecified: break;
    }
    return PL_COLOR_TRC_UNKNOWN;
}

[[nodiscard]] pl_color_system map_matrix(
    coremedia::MatrixCoefficients value) noexcept {
    switch (value) {
    case coremedia::MatrixCoefficients::Bt601: return PL_COLOR_SYSTEM_BT_601;
    case coremedia::MatrixCoefficients::Bt709: return PL_COLOR_SYSTEM_BT_709;
    case coremedia::MatrixCoefficients::Bt2020: return PL_COLOR_SYSTEM_BT_2020_NC;
    case coremedia::MatrixCoefficients::Unspecified: break;
    }
    return PL_COLOR_SYSTEM_UNKNOWN;
}

class PlaceboPreviewRenderer final : public ILinuxPreviewRenderer {
public:
    PlaceboPreviewRenderer(std::uint32_t target_width,
        std::uint32_t target_height, const std::uint8_t* device_uuid,
        bool exportable)
        : width_(target_width), height_(target_height) {
        if (width_ == 0 || height_ == 0)
            throw std::invalid_argument("the preview target has no area");

        struct pl_log_params log_params = pl_log_default_params;
        log_params.log_level = PL_LOG_WARN;
        log_ = pl_log_create(PL_API_VER, &log_params);
        if (log_ == nullptr) throw std::runtime_error("pl_log_create failed");

        // Prefer the device Vulkan Video decodes on, so decoded frames can be
        // sampled directly. A machine where FFmpeg cannot create it still gets a
        // renderer of its own, which works from downloaded frames.
        std::string shared_error;
        shared_device_ = acquire_linux_vulkan_device(device_uuid, shared_error);
        if (shared_device_) {
            vulkan_ = import_shared_device();
            if (vulkan_ == nullptr) shared_device_.reset();
        }
        if (vulkan_ == nullptr) {
            struct pl_vulkan_params vulkan_params = pl_vulkan_default_params;
            // Same physical device as the importer, or the handover fails later
            // in a place that does not name the cause.
            if (device_uuid != nullptr)
                std::memcpy(vulkan_params.device_uuid, device_uuid, 16);
            vulkan_ = pl_vulkan_create(log_, &vulkan_params);
        }
        if (vulkan_ == nullptr) {
            destroy();
            throw std::runtime_error("pl_vulkan_create failed: no usable Vulkan device");
        }
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(vulkan_->phys_device, &properties);
        device_name_ = properties.deviceName;
        // A software rasteriser (Mesa's lavapipe) gets the single-pass path: the
        // multi-pass scalers cost far more on a CPU, and on lavapipe with
        // libplacebo 6 they also produce stray lines at some downscales.
        render_params_ = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU
            ? &pl_render_fast_params : &pl_render_default_params;

        struct pl_tex_params target_params = {};
        target_params.w = static_cast<int>(width_);
        target_params.h = static_cast<int>(height_);
        target_params.format = pl_find_fmt(vulkan_->gpu, PL_FMT_UNORM, 4, 8, 8,
            static_cast<pl_fmt_caps>(PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE));
        if (target_params.format == nullptr) {
            destroy();
            throw std::runtime_error("no renderable host-readable RGBA8 format");
        }
        target_params.renderable = true;
        target_params.host_readable = true;
        target_params.sampleable = true;
        // Exportable when the platform allows it. Not fatal if it does not: the
        // readback path is what the acceptance tool uses, and a machine that
        // cannot share a Vulkan image should say so rather than refuse to render.
        // Some drivers (Mesa's lavapipe, several virtual GPUs) export memory
        // but not semaphores. The image is still shared then, and the handover
        // is synchronised on the host instead; see export_surface.
        const bool can_export = exportable &&
            (vulkan_->gpu->export_caps.tex & PL_HANDLE_FD) != 0;
        host_synchronized_ = can_export &&
            (vulkan_->gpu->export_caps.sync & PL_HANDLE_FD) == 0;
        if (can_export) target_params.export_handle = PL_HANDLE_FD;
        target_ = pl_tex_create(vulkan_->gpu, &target_params);
        if (target_ == nullptr) {
            destroy();
            throw std::runtime_error("pl_tex_create failed for the preview target");
        }
        if (can_export) export_surface();

        renderer_ = pl_renderer_create(log_, vulkan_->gpu);
        if (renderer_ == nullptr) {
            destroy();
            throw std::runtime_error("pl_renderer_create failed");
        }
    }

    ~PlaceboPreviewRenderer() override { destroy(); }

    PlaceboPreviewRenderer(const PlaceboPreviewRenderer&) = delete;
    PlaceboPreviewRenderer& operator=(const PlaceboPreviewRenderer&) = delete;

    [[nodiscard]] bool present(const DecodedFrame& frame) override {
        last_error_.clear();
        // Take the image back from the importer before drawing into it. Waiting
        // on `available` is what stops us overwriting a frame it is still
        // sampling; the first present has nothing to take back.
        release_from_importer(available_);
        if (frame.width == 0 || frame.height == 0)
            return fail("the decoded frame is empty");
        if (is_on_this_device(frame)) return present_shared(frame);
        if (frame.nv12.empty() && frame.gpu_frame) {
            // Decoded on a different device: bring the pixels through the host.
            auto downloaded = frame;
            if (!detail::materialize_gpu_frame(downloaded))
                return fail("cannot download the GPU frame");
            return present_downloaded(downloaded);
        }
        return present_downloaded(frame);
    }

private:
    [[nodiscard]] pl_vulkan import_shared_device() noexcept {
        const auto* context = reinterpret_cast<AVHWDeviceContext*>(
            shared_device_->av_device()->data);
        const auto* vulkan = static_cast<const AVVulkanDeviceContext*>(
            context->hwctx);

        // The first family with the capability that also has `without` unset,
        // falling back to any family with the capability.
        const auto families = queue_families(*vulkan);
        const auto queue = [vulkan, &families](VkQueueFlags wanted,
                                               VkQueueFlags without) {
            pl_vulkan_queue result{};
            for (const bool strict : {true, false}) {
                for (const auto& family : families) {
                    if ((family.flags & wanted) == 0 ||
                        (strict && (family.flags & without) != 0)) continue;
                    result.index = family.index;
                    result.count = family.count;
                    set_queue_flags(result, *vulkan);
                    return result;
                }
            }
            return result;
        };

        struct pl_vulkan_import_params params = {};
        params.instance = vulkan->inst;
        params.get_proc_addr = vulkan->get_proc_addr;
        params.phys_device = vulkan->phys_dev;
        params.device = vulkan->act_dev;
        params.extensions = vulkan->enabled_dev_extensions;
        params.num_extensions = vulkan->nb_enabled_dev_extensions;
        params.queue_graphics = queue(VK_QUEUE_GRAPHICS_BIT, 0);
        params.queue_compute = queue(VK_QUEUE_COMPUTE_BIT, VK_QUEUE_GRAPHICS_BIT);
        params.queue_transfer = queue(VK_QUEUE_TRANSFER_BIT,
            VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT);
        params.features = &vulkan->device_features;
#if !defined(FF_API_VULKAN_SYNC_QUEUES) || FF_API_VULKAN_SYNC_QUEUES
        // Decoding and rendering submit from different threads, so both must
        // take the same queue locks. FFmpeg deprecates these callbacks in favour
        // of VK_KHR_internally_synchronized_queues and leaves them null when
        // that extension makes locking unnecessary.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        if (vulkan->lock_queue != nullptr && vulkan->unlock_queue != nullptr) {
            params.queue_ctx = const_cast<AVHWDeviceContext*>(context);
            params.lock_queue = [](void* opaque, std::uint32_t family,
                                    std::uint32_t index) {
                auto* device = static_cast<AVHWDeviceContext*>(opaque);
                static_cast<AVVulkanDeviceContext*>(device->hwctx)->lock_queue(
                    device, family, index);
            };
            params.unlock_queue = [](void* opaque, std::uint32_t family,
                                      std::uint32_t index) {
                auto* device = static_cast<AVHWDeviceContext*>(opaque);
                static_cast<AVVulkanDeviceContext*>(device->hwctx)->unlock_queue(
                    device, family, index);
            };
        }
#pragma GCC diagnostic pop
#endif
        return pl_vulkan_import(log_, &params);
    }

    [[nodiscard]] bool is_on_this_device(const DecodedFrame& frame) const noexcept {
        if (!shared_device_ || !frame.gpu_frame ||
            frame.gpu_frame->shared_handle == nullptr) return false;
        const auto* source = static_cast<const AVFrame*>(
            frame.gpu_frame->shared_handle);
        if (source->format != AV_PIX_FMT_VULKAN ||
            source->hw_frames_ctx == nullptr) return false;
        const auto* frames = reinterpret_cast<const AVHWFramesContext*>(
            source->hw_frames_ctx->data);
        const auto* vulkan = static_cast<const AVVulkanDeviceContext*>(
            frames->device_ctx->hwctx);
        return vulkan->act_dev == vulkan_->device;
    }

    // Samples the decoder surface in place.
    [[nodiscard]] bool present_shared(const DecodedFrame& frame) {
        struct pl_avframe_params params = {};
        params.frame = static_cast<const AVFrame*>(frame.gpu_frame->shared_handle);
        struct pl_frame image = {};
        if (!pl_map_avframe_ex(vulkan_->gpu, &image, &params))
            return fail("pl_map_avframe_ex failed");
        describe_image(frame, image);
        const bool rendered = render(image);
        pl_unmap_avframe(vulkan_->gpu, &image);
        if (rendered) zero_copy_ = true;
        return rendered;
    }

    [[nodiscard]] bool present_downloaded(const DecodedFrame& frame) {
        if (frame.nv12.empty()) return fail("the decoded frame is empty");
        const bool ten_bit = frame.pixel_format == PixelFormat::P010;
        const int component_bytes = ten_bit ? 2 : 1;
        const auto luma_stride = static_cast<std::size_t>(frame.stride);
        const auto luma_bytes = luma_stride * frame.height;
        const auto chroma_bytes = luma_stride * (frame.height / 2U);
        if (frame.nv12.size() < luma_bytes + chroma_bytes)
            return fail("the decoded frame is shorter than its own geometry");

        // Plane 0 is single-component luma, plane 1 is the interleaved chroma
        // pair. Both are the same stride because the buffer is tightly packed.
        if (!upload_plane(0, frame.nv12.data(), luma_stride, frame.width,
                frame.height, 1, component_bytes)) {
            return false;
        }
        if (!upload_plane(1, frame.nv12.data() + luma_bytes, luma_stride,
                frame.width / 2U, frame.height / 2U, 2, component_bytes)) {
            return false;
        }

        struct pl_frame image = {};
        image.num_planes = 2;
        image.planes[0].texture = planes_[0];
        image.planes[0].components = 1;
        image.planes[0].component_mapping[0] = PL_CHANNEL_Y;
        image.planes[1].texture = planes_[1];
        image.planes[1].components = 2;
        image.planes[1].component_mapping[0] = PL_CHANNEL_U;
        image.planes[1].component_mapping[1] = PL_CHANNEL_V;
        // P010 carries 10 significant bits in the high end of each 16-bit word;
        // saying so is what stops libplacebo treating it as a 16-bit signal.
        image.repr.bits.sample_depth = ten_bit ? 16 : 8;
        image.repr.bits.color_depth = ten_bit ? 10 : 8;
        image.repr.bits.bit_shift = ten_bit ? 6 : 0;
        describe_image(frame, image);
        if (!render(image)) return false;
        zero_copy_ = false;
        return true;
    }

    // Applies the frame's own colour description and visible size. The decoder
    // has already merged the stream metadata with the format description, so
    // both upload paths treat colour identically.
    static void describe_image(const DecodedFrame& frame,
        struct pl_frame& image) noexcept {
        image.repr.sys = map_matrix(frame.color.matrix);
        image.repr.levels = frame.color.range == coremedia::ColorRange::Full
            ? PL_COLOR_LEVELS_FULL
            : PL_COLOR_LEVELS_LIMITED;
        image.color.primaries = map_primaries(frame.color.primaries);
        image.color.transfer = map_transfer(frame.color.transfer);
        image.crop = pl_rect2df{0.0F, 0.0F, static_cast<float>(frame.width),
            static_cast<float>(frame.height)};
        // DecodedFrame carries no chroma siting, and the Windows preview samples
        // chroma centred. Pin it so a mapped surface, which arrives tagged from
        // the bitstream, renders exactly like an uploaded one.
        pl_frame_set_chroma_location(&image, PL_CHROMA_CENTER);
    }

    [[nodiscard]] bool render(const struct pl_frame& image) {
        struct pl_frame target = {};
        target.num_planes = 1;
        target.planes[0].texture = target_;
        target.planes[0].components = 4;
        target.planes[0].component_mapping[0] = PL_CHANNEL_R;
        target.planes[0].component_mapping[1] = PL_CHANNEL_G;
        target.planes[0].component_mapping[2] = PL_CHANNEL_B;
        target.planes[0].component_mapping[3] = PL_CHANNEL_A;
        target.repr.sys = PL_COLOR_SYSTEM_RGB;
        target.repr.levels = PL_COLOR_LEVELS_FULL;
        target.repr.bits.sample_depth = 8;
        target.repr.bits.color_depth = 8;
        target.color = pl_color_space_srgb;
        target.crop = pl_rect2df{0.0F, 0.0F, static_cast<float>(width_),
            static_cast<float>(height_)};
        // Letterbox rather than stretch: the phone's aspect ratio is the point.
        pl_rect2df_aspect_copy(&target.crop, &image.crop, 0.0F);
        // Store the image bottom-up, because that is the orientation the importer
        // samples in. Avalonia's importer reads Y opposite to libplacebo, which
        // the S3 spike hit as an upside-down window and fixed the same way; a
        // crop with y0 > y1 is how libplacebo is told to flip. read_back_rgba
        // undoes it so the diagnostic path still returns top-down rows.
        std::swap(target.crop.y0, target.crop.y1);

        if (!pl_render_image(renderer_, &image, &target, render_params_)) {
            return fail("pl_render_image failed");
        }

        // Hand the image over. This is also what signals `render_completed`, and
        // without it the importer waits for a signal that never comes: the
        // compositor's present call simply never returns.
        if (exported_.valid) {
            struct pl_vulkan_hold_params hold = {};
            hold.tex = target_;
            hold.layout = SharedLayout;
            hold.qf = VK_QUEUE_FAMILY_IGNORED;
            if (host_synchronized_) {
                hold.semaphore.sem = host_done_;
                hold.semaphore.value = ++host_value_;
            } else {
                hold.semaphore.sem = render_completed_;
            }
            if (!pl_vulkan_hold_ex(vulkan_->gpu, &hold))
                return fail("pl_vulkan_hold_ex failed");
            held_ = true;
            // A binary semaphore may only be waited on once its signal has been
            // submitted, so hand the work to the GPU before returning.
            pl_gpu_flush(vulkan_->gpu);
            if (host_synchronized_) {
                // No semaphore crosses to the importer, so the image must be
                // finished before it is told about it.
                VkSemaphoreWaitInfo wait{};
                wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
                wait.semaphoreCount = 1;
                wait.pSemaphores = &host_done_;
                wait.pValues = &host_value_;
                constexpr std::uint64_t FiveSeconds = 5'000'000'000ULL;
                if (vkWaitSemaphores(vulkan_->device, &wait, FiveSeconds) !=
                    VK_SUCCESS) return fail("the preview render did not finish");
            }
        }
        return true;
    }

public:
    [[nodiscard]] bool read_back_rgba(
        std::span<std::uint8_t> destination) override {
        last_error_.clear();
        // Reading contends with the importer for the same image, so take it back
        // first. No semaphore: this path has no importer to wait for.
        release_from_importer(VK_NULL_HANDLE);
        const auto required = static_cast<std::size_t>(width_) * height_ * 4U;
        if (destination.size() < required)
            return fail("the readback buffer is smaller than the target");
        struct pl_tex_transfer_params transfer = {};
        transfer.tex = target_;
        transfer.ptr = destination.data();
        if (!pl_tex_download(vulkan_->gpu, &transfer))
            return fail("pl_tex_download failed");

        // The target holds the image bottom-up for the importer, so reverse the
        // rows here: callers of this path compare against top-down references.
        const auto row_bytes = static_cast<std::size_t>(width_) * 4U;
        std::vector<std::uint8_t> scratch(row_bytes);
        for (std::uint32_t row = 0; row < height_ / 2U; ++row) {
            auto* top = destination.data() + row * row_bytes;
            auto* bottom = destination.data() +
                (static_cast<std::size_t>(height_) - 1U - row) * row_bytes;
            std::memcpy(scratch.data(), top, row_bytes);
            std::memcpy(top, bottom, row_bytes);
            std::memcpy(bottom, scratch.data(), row_bytes);
        }
        return true;
    }

    [[nodiscard]] ExportedSurface exported_surface() const noexcept override {
        return exported_;
    }

    [[nodiscard]] std::uint32_t target_width() const noexcept override {
        return width_;
    }
    [[nodiscard]] std::uint32_t target_height() const noexcept override {
        return height_;
    }
    [[nodiscard]] std::string_view device_name() const noexcept override {
        return device_name_;
    }
    [[nodiscard]] std::string_view last_error() const noexcept override {
        return last_error_;
    }
    [[nodiscard]] bool zero_copy() const noexcept override { return zero_copy_; }

private:
    void release_from_importer(VkSemaphore wait) noexcept {
        if (!held_) return;
        struct pl_vulkan_release_params release = {};
        release.tex = target_;
        release.layout = SharedLayout;
        release.qf = VK_QUEUE_FAMILY_IGNORED;
        release.semaphore.sem = wait;
        pl_vulkan_release_ex(vulkan_->gpu, &release);
        held_ = false;
    }

    [[nodiscard]] bool fail(std::string message) {
        last_error_ = std::move(message);
        return false;
    }

    // Recreates the plane texture when the geometry or depth changed, then
    // uploads. Keeping the textures between frames is what makes a steady stream
    // cheap; the capture geometry only changes on rotation.
    [[nodiscard]] bool upload_plane(std::size_t index, const std::uint8_t* data,
        std::size_t stride, std::uint32_t width, std::uint32_t height,
        int components, int component_bytes) {
        if (width == 0 || height == 0) return fail("a frame plane has no area");
        pl_fmt format = pl_find_fmt(vulkan_->gpu, PL_FMT_UNORM, components,
            component_bytes * 8, component_bytes * 8,
            static_cast<pl_fmt_caps>(PL_FMT_CAP_SAMPLEABLE | PL_FMT_CAP_LINEAR));
        if (format == nullptr) {
            return fail(std::format("no sampleable {}x{}-bit plane format",
                components, component_bytes * 8));
        }
        struct pl_tex_params params = {};
        params.w = static_cast<int>(width);
        params.h = static_cast<int>(height);
        params.format = format;
        params.sampleable = true;
        params.host_writable = true;
        if (!pl_tex_recreate(vulkan_->gpu, &planes_[index], &params))
            return fail("pl_tex_recreate failed for a frame plane");

        struct pl_tex_transfer_params transfer = {};
        transfer.tex = planes_[index];
        transfer.ptr = const_cast<std::uint8_t*>(data);
        transfer.row_pitch = stride;
        if (!pl_tex_upload(vulkan_->gpu, &transfer))
            return fail("pl_tex_upload failed for a frame plane");
        return true;
    }

    // Publishes the shared memory handle libplacebo already produced for the
    // target, plus one semaphore in each direction. The pair is what makes the
    // handover safe: without them an importer would sample a half-drawn image.
    void export_surface() noexcept {
        if (host_synchronized_) {
            // The renderer waits for its own render on the host, and the
            // importer finishes its copy before the next present; both
            // descriptors are -1 to tell the importer so.
            struct pl_vulkan_sem_params timeline = {};
            timeline.type = VK_SEMAPHORE_TYPE_TIMELINE;
            timeline.initial_value = 0;
            host_done_ = pl_vulkan_sem_create(vulkan_->gpu, &timeline);
            if (host_done_ == VK_NULL_HANDLE) return;
            fill_exported();
            exported_.valid = exported_.memory_fd >= 0;
            return;
        }
        struct pl_vulkan_sem_params semaphore_params = {};
        semaphore_params.type = VK_SEMAPHORE_TYPE_BINARY;
        semaphore_params.export_handle = PL_HANDLE_FD;
        semaphore_params.out_handle = &render_completed_handle_;
        render_completed_ = pl_vulkan_sem_create(vulkan_->gpu, &semaphore_params);
        if (render_completed_ == VK_NULL_HANDLE) return;
        semaphore_params.out_handle = &available_handle_;
        available_ = pl_vulkan_sem_create(vulkan_->gpu, &semaphore_params);
        if (available_ == VK_NULL_HANDLE) return;
        fill_exported();
        exported_.valid = exported_.memory_fd >= 0 &&
            exported_.render_completed_fd >= 0 && exported_.available_fd >= 0;
    }

    void fill_exported() noexcept {
        // The importer needs the exact VkFormat rather than a guess derived from
        // the layout, and unwrapping is how libplacebo reports it.
        VkFormat vk_format{};
        VkImageUsageFlags vk_usage{};
        (void)pl_vulkan_unwrap(vulkan_->gpu, target_, &vk_format, &vk_usage);

        exported_.memory_fd = target_->shared_mem.handle.fd;
        exported_.render_completed_fd = render_completed_handle_.fd;
        exported_.available_fd = available_handle_.fd;
        exported_.allocation_size = target_->shared_mem.size;
        exported_.allocation_offset = target_->shared_mem.offset;
        exported_.width = width_;
        exported_.height = height_;
        exported_.vk_format = static_cast<std::uint32_t>(vk_format);
        exported_.vk_usage = static_cast<std::uint32_t>(vk_usage);
    }

    void destroy() noexcept {
        if (vulkan_ != nullptr) {
            release_from_importer(VK_NULL_HANDLE);
            if (render_completed_ != VK_NULL_HANDLE)
                pl_vulkan_sem_destroy(vulkan_->gpu, &render_completed_);
            if (available_ != VK_NULL_HANDLE)
                pl_vulkan_sem_destroy(vulkan_->gpu, &available_);
            if (host_done_ != VK_NULL_HANDLE)
                pl_vulkan_sem_destroy(vulkan_->gpu, &host_done_);
        }
        destroy_textures();
    }

    void destroy_textures() noexcept {
        if (vulkan_ != nullptr) {
            for (auto& plane : planes_) pl_tex_destroy(vulkan_->gpu, &plane);
            pl_tex_destroy(vulkan_->gpu, &target_);
        }
        pl_renderer_destroy(&renderer_);
        pl_vulkan_destroy(&vulkan_);
        pl_log_destroy(&log_);
    }

    std::uint32_t width_{};
    std::uint32_t height_{};
    // Declared before the libplacebo objects that borrow its VkDevice.
    std::shared_ptr<LinuxVulkanDevice> shared_device_;
    bool zero_copy_{};
    pl_log log_{};
    pl_vulkan vulkan_{};
    pl_renderer renderer_{};
    pl_tex target_{};
    pl_tex planes_[2]{};
    VkSemaphore render_completed_{VK_NULL_HANDLE};
    VkSemaphore available_{VK_NULL_HANDLE};
    bool held_{};
    const pl_render_params* render_params_{&pl_render_default_params};
    // Set when the driver shares memory but not semaphores.
    bool host_synchronized_{};
    VkSemaphore host_done_{VK_NULL_HANDLE};
    std::uint64_t host_value_{};
    pl_handle render_completed_handle_{.fd = -1};
    pl_handle available_handle_{.fd = -1};
    ExportedSurface exported_;
    std::string device_name_;
    std::string last_error_;
};

} // namespace

std::unique_ptr<ILinuxPreviewRenderer> make_placebo_preview_renderer(
    std::uint32_t target_width, std::uint32_t target_height,
    const std::uint8_t* device_uuid, bool exportable) {
    return std::make_unique<PlaceboPreviewRenderer>(target_width, target_height,
        device_uuid, exportable);
}

} // namespace iPhoneMirror::media
