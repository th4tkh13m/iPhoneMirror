// SPDX-License-Identifier: GPL-3.0-only
//
// Brings Core's exported preview image onto the window's Vulkan device.
//
// Core renders on its own device into one exportable image and hands it over
// with a pair of binary semaphores. This copies that image, on the GPU, into an
// image the scene graph owns, so Qt never has to take part in the handover and
// its layout tracking stays simple.

#pragma once

#include <vulkan/vulkan.h>

#include "iPhoneMirror/LinuxPreviewApi.h"

#include <string>

class VulkanFrame final {
public:
    VulkanFrame(VkPhysicalDevice physical, VkDevice device, VkQueue queue,
        std::uint32_t queue_family) noexcept;
    ~VulkanFrame();

    VulkanFrame(const VulkanFrame&) = delete;
    VulkanFrame& operator=(const VulkanFrame&) = delete;

    // Imports the surface Core currently exports. Call once per instance.
    [[nodiscard]] bool import(const iPhoneMirror::LinuxPreviewSurface& surface,
        std::string& error);

    // Takes one handover: waits for Core, copies, and hands the image back.
    // Must follow each successful im_linux_preview_present_latest exactly once.
    [[nodiscard]] bool copy(std::string& error);

    // The image to sample, upright, in SHADER_READ_ONLY_OPTIMAL after copy().
    [[nodiscard]] VkImage image() const noexcept { return local_; }
    [[nodiscard]] std::uint32_t width() const noexcept { return width_; }
    [[nodiscard]] std::uint32_t height() const noexcept { return height_; }

private:
    VkPhysicalDevice physical_;
    VkDevice device_;
    VkQueue queue_;
    std::uint32_t queue_family_;
    std::uint32_t width_{};
    std::uint32_t height_{};
    VkImage shared_{};
    VkDeviceMemory shared_memory_{};
    VkImage local_{};
    VkDeviceMemory local_memory_{};
    VkSemaphore render_completed_{};
    VkSemaphore available_{};
    VkCommandPool pool_{};
    VkCommandBuffer commands_{};
    VkFence fence_{};
    bool copied_{};
    // The driver shares no semaphores: each copy finishes before returning.
    bool host_synchronized_{};

    [[nodiscard]] std::uint32_t device_local_type(std::uint32_t allowed) const noexcept;
    [[nodiscard]] bool import_semaphore(int source_fd, VkSemaphore& semaphore,
        std::string& error);
};
