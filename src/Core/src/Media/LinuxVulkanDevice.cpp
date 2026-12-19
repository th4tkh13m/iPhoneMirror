// SPDX-License-Identifier: GPL-3.0-only

#include "Media/LinuxVulkanDevice.h"

extern "C" {
#include <libavutil/buffer.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vulkan.h>
}

#include <algorithm>
#include <format>
#include <mutex>
#include <utility>

namespace iPhoneMirror::media {

namespace {

// FFmpeg selects devices by enumeration index, so finding a UUID means opening
// candidates in order. No desktop has anywhere near this many.
constexpr int MaximumProbedDevices = 8;

std::mutex device_mutex;
// Weak on purpose: the device goes away with its last user instead of being torn
// down during static destruction, after the Vulkan loader may already be gone.
std::weak_ptr<LinuxVulkanDevice> live_device;

[[nodiscard]] std::shared_ptr<LinuxVulkanDevice> create_device(
    const char* selector, std::string& error) {
    AVBufferRef* raw{};
    if (const int result = av_hwdevice_ctx_create(&raw, AV_HWDEVICE_TYPE_VULKAN,
            selector, nullptr, 0);
        result < 0) {
        char text[AV_ERROR_MAX_STRING_SIZE]{};
        (void)av_strerror(result, text, sizeof text);
        error = std::format("cannot create a Vulkan device: {}", text);
        return nullptr;
    }
    const auto* context = reinterpret_cast<const AVHWDeviceContext*>(raw->data);
    const auto* vulkan = static_cast<const AVVulkanDeviceContext*>(context->hwctx);

    VkPhysicalDeviceIDProperties identity{};
    identity.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &identity;
    const auto query = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
        vulkan->get_proc_addr(vulkan->inst, "vkGetPhysicalDeviceProperties2"));
    if (query == nullptr) {
        av_buffer_unref(&raw);
        error = "the Vulkan loader has no vkGetPhysicalDeviceProperties2";
        return nullptr;
    }
    query(vulkan->phys_dev, &properties);

    std::array<std::uint8_t, 16> uuid{};
    std::copy_n(identity.deviceUUID, uuid.size(), uuid.begin());
    try {
        return std::make_shared<LinuxVulkanDevice>(raw, uuid,
            properties.properties.deviceName);
    } catch (...) {
        av_buffer_unref(&raw);
        throw;
    }
}

// FFmpeg 7.1 lists queue families with their capabilities; older releases have
// one field per role, with -1 for a role the device cannot fill.
template <typename Context>
[[nodiscard]] bool has_decode_queue(const Context& vulkan) noexcept {
    if constexpr (requires { vulkan.nb_qf; vulkan.qf[0].flags; }) {
        for (int index = 0; index < vulkan.nb_qf; ++index) {
            if ((vulkan.qf[index].flags & VK_QUEUE_VIDEO_DECODE_BIT_KHR) != 0 &&
                vulkan.qf[index].num > 0) return true;
        }
        return false;
    } else {
        return vulkan.queue_family_decode_index >= 0 &&
            vulkan.nb_decode_queues > 0;
    }
}

} // namespace

bool LinuxVulkanDevice::can_decode_video() const noexcept {
    if (device_ == nullptr) return false;
    const auto* context = reinterpret_cast<const AVHWDeviceContext*>(device_->data);
    const auto* vulkan = static_cast<const AVVulkanDeviceContext*>(context->hwctx);
    return vulkan != nullptr && has_decode_queue(*vulkan);
}

LinuxVulkanDevice::LinuxVulkanDevice(AVBufferRef* device,
    const std::array<std::uint8_t, 16>& uuid, std::string name) noexcept
    : device_(device), uuid_(uuid), name_(std::move(name)) {}

LinuxVulkanDevice::~LinuxVulkanDevice() { av_buffer_unref(&device_); }

std::shared_ptr<LinuxVulkanDevice> acquire_linux_vulkan_device(
    const std::uint8_t* uuid, std::string& error) noexcept {
    try {
        std::scoped_lock lock(device_mutex);
        error.clear();
        const auto matches = [uuid](const LinuxVulkanDevice& device) {
            return uuid == nullptr ||
                std::equal(device.uuid().begin(), device.uuid().end(), uuid);
        };
        if (auto existing = live_device.lock(); existing && matches(*existing))
            return existing;

        if (uuid == nullptr) {
            auto created = create_device(nullptr, error);
            live_device = created;
            return created;
        }
        for (int index = 0; index < MaximumProbedDevices; ++index) {
            const auto selector = std::to_string(index);
            auto candidate = create_device(selector.c_str(), error);
            if (!candidate) continue;
            if (matches(*candidate)) {
                live_device = candidate;
                error.clear();
                return candidate;
            }
        }
        if (error.empty()) error = "no Vulkan device matches the requested UUID";
        return nullptr;
    } catch (...) {
        error = "unexpected exception while creating the Vulkan device";
        return nullptr;
    }
}

} // namespace iPhoneMirror::media
