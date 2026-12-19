// SPDX-License-Identifier: GPL-3.0-only

#include "VulkanFrame.h"

#include <unistd.h>

#include <format>
#include <limits>

namespace {

constexpr std::uint32_t NoMemoryType = std::numeric_limits<std::uint32_t>::max();

[[nodiscard]] bool check(VkResult result, const char* what, std::string& error) {
    if (result == VK_SUCCESS) return true;
    error = std::format("{} failed ({})", what, static_cast<int>(result));
    return false;
}

void transition(VkCommandBuffer commands, VkImage image, VkImageLayout from,
    VkImageLayout to, VkPipelineStageFlags source_stage,
    VkAccessFlags source_access, VkPipelineStageFlags destination_stage,
    VkAccessFlags destination_access) {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcAccessMask = source_access;
    barrier.dstAccessMask = destination_access;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(commands, source_stage, destination_stage, 0, 0,
        nullptr, 0, nullptr, 1, &barrier);
}

[[nodiscard]] VkImageCreateInfo image_info(std::uint32_t width,
    std::uint32_t height, VkFormat format, VkImageUsageFlags usage) {
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {width, height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return info;
}

} // namespace

VulkanFrame::VulkanFrame(VkPhysicalDevice physical, VkDevice device,
    VkQueue queue, std::uint32_t queue_family) noexcept
    : physical_(physical), device_(device), queue_(queue),
      queue_family_(queue_family) {}

VulkanFrame::~VulkanFrame() {
    // Covers both our copy and the scene graph frames sampling the local image,
    // which are submitted on this queue.
    (void)vkQueueWaitIdle(queue_);
    vkDestroyFence(device_, fence_, nullptr);
    vkDestroyCommandPool(device_, pool_, nullptr);
    vkDestroySemaphore(device_, render_completed_, nullptr);
    vkDestroySemaphore(device_, available_, nullptr);
    vkDestroyImage(device_, shared_, nullptr);
    vkFreeMemory(device_, shared_memory_, nullptr);
    vkDestroyImage(device_, local_, nullptr);
    vkFreeMemory(device_, local_memory_, nullptr);
}

std::uint32_t VulkanFrame::device_local_type(std::uint32_t allowed) const noexcept {
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(physical_, &properties);
    for (std::uint32_t index = 0; index < properties.memoryTypeCount; ++index) {
        if ((allowed & (1U << index)) != 0 &&
            (properties.memoryTypes[index].propertyFlags &
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0) return index;
    }
    return NoMemoryType;
}

// Core keeps ownership of its descriptors, and a successful import consumes the
// one passed in, so each import gets a duplicate.
bool VulkanFrame::import_semaphore(int source_fd, VkSemaphore& semaphore,
    std::string& error) {
    const auto import = reinterpret_cast<PFN_vkImportSemaphoreFdKHR>(
        vkGetDeviceProcAddr(device_, "vkImportSemaphoreFdKHR"));
    if (import == nullptr) {
        error = "VK_KHR_external_semaphore_fd is not enabled";
        return false;
    }
    VkSemaphoreCreateInfo create{};
    create.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    if (!check(vkCreateSemaphore(device_, &create, nullptr, &semaphore),
            "vkCreateSemaphore", error)) return false;
    VkImportSemaphoreFdInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR;
    info.semaphore = semaphore;
    info.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
    info.fd = ::dup(source_fd);
    if (info.fd < 0) {
        error = "cannot duplicate a semaphore descriptor";
        return false;
    }
    if (!check(import(device_, &info), "vkImportSemaphoreFdKHR", error)) {
        ::close(info.fd);
        return false;
    }
    return true;
}

bool VulkanFrame::import(const iPhoneMirror::LinuxPreviewSurface& surface,
    std::string& error) {
    width_ = surface.width;
    height_ = surface.height;
    const auto format = static_cast<VkFormat>(surface.vk_format);

    // The exported image, recreated with the exporter's parameters.
    VkExternalMemoryImageCreateInfo external{};
    external.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
    external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    auto shared_info = image_info(width_, height_, format, surface.vk_usage);
    shared_info.pNext = &external;
    if (!check(vkCreateImage(device_, &shared_info, nullptr, &shared_),
            "vkCreateImage(shared)", error)) return false;
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, shared_, &requirements);

    VkMemoryDedicatedAllocateInfo dedicated{};
    dedicated.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
    dedicated.image = shared_;
    VkImportMemoryFdInfoKHR imported{};
    imported.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR;
    // An offset means the image shares a larger allocation, which then cannot
    // have been dedicated to it.
    imported.pNext = surface.allocation_offset == 0 ? &dedicated : nullptr;
    imported.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    imported.fd = ::dup(surface.memory_fd);
    if (imported.fd < 0) {
        error = "cannot duplicate the memory descriptor";
        return false;
    }
    VkMemoryAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocate.pNext = &imported;
    allocate.allocationSize = surface.allocation_offset + surface.allocation_size;
    allocate.memoryTypeIndex = device_local_type(requirements.memoryTypeBits);
    if (allocate.memoryTypeIndex == NoMemoryType ||
        !check(vkAllocateMemory(device_, &allocate, nullptr, &shared_memory_),
            "vkAllocateMemory(import)", error)) {
        ::close(imported.fd);
        if (error.empty()) error = "no device-local memory type";
        return false;
    }
    if (!check(vkBindImageMemory(device_, shared_, shared_memory_,
            surface.allocation_offset), "vkBindImageMemory(shared)", error))
        return false;

    const auto local_info = image_info(width_, height_, format,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    if (!check(vkCreateImage(device_, &local_info, nullptr, &local_),
            "vkCreateImage(local)", error)) return false;
    vkGetImageMemoryRequirements(device_, local_, &requirements);
    allocate.pNext = nullptr;
    allocate.allocationSize = requirements.size;
    allocate.memoryTypeIndex = device_local_type(requirements.memoryTypeBits);
    if (allocate.memoryTypeIndex == NoMemoryType) {
        error = "no device-local memory type";
        return false;
    }
    if (!check(vkAllocateMemory(device_, &allocate, nullptr, &local_memory_),
            "vkAllocateMemory(local)", error) ||
        !check(vkBindImageMemory(device_, local_, local_memory_, 0),
            "vkBindImageMemory(local)", error)) return false;

    // Without semaphores Core finishes each frame before handing it over, and
    // copy() finishes before returning, so nothing is shared on the GPU.
    host_synchronized_ = surface.render_completed_fd < 0 ||
        surface.available_fd < 0;
    if (!host_synchronized_ &&
        (!import_semaphore(surface.render_completed_fd, render_completed_, error) ||
         !import_semaphore(surface.available_fd, available_, error))) return false;

    VkCommandPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex = queue_family_;
    if (!check(vkCreateCommandPool(device_, &pool, nullptr, &pool_),
            "vkCreateCommandPool", error)) return false;
    VkCommandBufferAllocateInfo buffers{};
    buffers.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    buffers.commandPool = pool_;
    buffers.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    buffers.commandBufferCount = 1;
    VkFenceCreateInfo fence{};
    fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    return check(vkAllocateCommandBuffers(device_, &buffers, &commands_),
               "vkAllocateCommandBuffers", error) &&
        check(vkCreateFence(device_, &fence, nullptr, &fence_),
            "vkCreateFence", error);
}

bool VulkanFrame::copy(std::string& error) {
    constexpr std::uint64_t OneSecond = 1'000'000'000ULL;
    if (!check(vkWaitForFences(device_, 1, &fence_, VK_TRUE, OneSecond),
            "vkWaitForFences", error)) return false;

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check(vkBeginCommandBuffer(commands_, &begin), "vkBeginCommandBuffer",
            error)) return false;

    // Core hands the image over in TRANSFER_SRC_OPTIMAL and expects it back so.
    transition(commands_, shared_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    transition(commands_, local_,
        copied_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                : VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT);

    // Core stores the picture bottom-up, so the blit turns it over.
    VkImageBlit region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstSubresource = region.srcSubresource;
    const auto width = static_cast<std::int32_t>(width_);
    const auto height = static_cast<std::int32_t>(height_);
    region.srcOffsets[0] = {0, height, 0};
    region.srcOffsets[1] = {width, 0, 1};
    region.dstOffsets[0] = {0, 0, 0};
    region.dstOffsets[1] = {width, height, 1};
    vkCmdBlitImage(commands_, shared_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        local_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region,
        VK_FILTER_NEAREST);

    transition(commands_, local_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_SHADER_READ_BIT);
    if (!check(vkEndCommandBuffer(commands_), "vkEndCommandBuffer", error) ||
        !check(vkResetFences(device_, 1, &fence_), "vkResetFences", error))
        return false;

    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    if (!host_synchronized_) {
        submit.waitSemaphoreCount = 1;
        submit.pWaitSemaphores = &render_completed_;
        submit.pWaitDstStageMask = &wait_stage;
        submit.signalSemaphoreCount = 1;
        submit.pSignalSemaphores = &available_;
    }
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands_;
    if (!check(vkQueueSubmit(queue_, 1, &submit, fence_), "vkQueueSubmit", error))
        return false;
    copied_ = true;
    // Core may draw into the shared image as soon as this returns.
    return !host_synchronized_ ||
        check(vkWaitForFences(device_, 1, &fence_, VK_TRUE, OneSecond),
            "vkWaitForFences", error);
}
