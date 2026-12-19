// SPDX-License-Identifier: GPL-3.0-only
//
// The one Vulkan device shared by Vulkan Video decoding and preview rendering.
// A decoded image can only be sampled without a copy by the device that owns it,
// so the decoder and the renderer have to agree on a VkDevice rather than each
// creating their own. FFmpeg creates it, because it knows which video queues and
// extensions decoding needs; libplacebo imports it.

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

struct AVBufferRef;

namespace iPhoneMirror::media {

class LinuxVulkanDevice {
public:
    // Takes ownership of an initialized AV_HWDEVICE_TYPE_VULKAN reference.
    LinuxVulkanDevice(AVBufferRef* device, const std::array<std::uint8_t, 16>& uuid,
        std::string name) noexcept;
    ~LinuxVulkanDevice();

    LinuxVulkanDevice(const LinuxVulkanDevice&) = delete;
    LinuxVulkanDevice& operator=(const LinuxVulkanDevice&) = delete;

    [[nodiscard]] AVBufferRef* av_device() const noexcept { return device_; }
    [[nodiscard]] const std::array<std::uint8_t, 16>& uuid() const noexcept {
        return uuid_;
    }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    // Whether FFmpeg created a video decode queue on this device. Without one
    // (software rasterisers, GPUs without Vulkan Video) the decoder should not
    // offer Vulkan to libavcodec at all: it would fail on every sequence.
    [[nodiscard]] bool can_decode_video() const noexcept;

private:
    AVBufferRef* device_{};
    std::array<std::uint8_t, 16> uuid_{};
    std::string name_;
};

// Returns the live shared device, creating it when there is none. A non-null
// uuid (16 bytes) selects that physical device; null accepts whichever device is
// already live, so a decoder follows the renderer that was opened first.
// Returns null and fills `error` when no suitable device can be created.
[[nodiscard]] std::shared_ptr<LinuxVulkanDevice> acquire_linux_vulkan_device(
    const std::uint8_t* uuid, std::string& error) noexcept;

} // namespace iPhoneMirror::media
