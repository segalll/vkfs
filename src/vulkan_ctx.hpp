#pragma once

#include <vulkan/vulkan_raii.hpp>

#include <cstdint>
#include <utility>

namespace vkfs::vulkan {

// owns vulkan state for duration of execution
class VulkanCtx {
public:
    VulkanCtx();

    const vk::raii::Device& device() const { return device_; }
    const vk::raii::Queue& queue() const { return queue_; }
    const vk::raii::Image& image() const { return image_; }
    uint32_t host_visible_memory_type() const { return host_visible_memory_type_; }

    // record() runs against a borrowed command buffer that we then submit to queue
    template <typename Fn>
    void submit_oneshot(Fn&& record) {
        cmd_buffer_.begin(vk::CommandBufferBeginInfo{
            .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit,
        });
        std::forward<Fn>(record)(cmd_buffer_);
        cmd_buffer_.end();

        vk::CommandBuffer raw = *cmd_buffer_;
        queue_.submit(vk::SubmitInfo{
            .commandBufferCount = 1,
            .pCommandBuffers = &raw,
        }, nullptr);
        queue_.waitIdle();
        cmd_buffer_.reset();
    }

private:
    vk::raii::Context context_;
    vk::raii::Instance instance_;
    vk::raii::PhysicalDevice physical_device_;
    uint32_t queue_family_;
    uint32_t host_visible_memory_type_;
    vk::raii::Device device_;
    vk::raii::Queue queue_;
    vk::raii::CommandPool command_pool_;
    vk::raii::CommandBuffer cmd_buffer_;
    vk::raii::Image image_;
};

} // namespace vkfs::vulkan
