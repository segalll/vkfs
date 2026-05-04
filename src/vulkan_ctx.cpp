#include "vulkan_ctx.hpp"

#include <stdexcept>
#include <utility>

namespace vkfs::vulkan {

namespace {

constexpr uint32_t kImageExtent = 16384;
constexpr uint32_t kMipLevels = 15;

vk::raii::Instance make_instance(const vk::raii::Context& ctx) {
    vk::ApplicationInfo app{
        .pApplicationName = "vkfs",
        .applicationVersion = vk::makeApiVersion(0, 1, 0, 0),
        .pEngineName = "vkfs",
        .engineVersion = vk::makeApiVersion(0, 1, 0, 0),
        .apiVersion = vk::ApiVersion11,
    };
    return vk::raii::Instance{ ctx, vk::InstanceCreateInfo{ .pApplicationInfo = &app } };
}

bool device_supports_filesystem(const vk::raii::PhysicalDevice& dev) {
    auto features = dev.getFeatures();
    if (!features.sparseBinding || !features.sparseResidencyImage2D) return false;
    // restrict to cpu to ensure this runs on lavapipe
    if (dev.getProperties().deviceType != vk::PhysicalDeviceType::eCpu) return false;
    for (auto& qfp : dev.getQueueFamilyProperties()) {
        if ((qfp.queueFlags & vk::QueueFlagBits::eSparseBinding) &&
            (qfp.queueFlags & vk::QueueFlagBits::eTransfer)) {
            return true;
        }
    }
    return false;
}

vk::raii::PhysicalDevice pick_physical(const vk::raii::Instance& instance) {
    auto devices = vk::raii::PhysicalDevices{ instance };
    for (auto& dev : devices) {
        if (device_supports_filesystem(dev)) return std::move(dev);
    }
    throw std::runtime_error("no supported physical device");
}

uint32_t find_queue_family(const vk::raii::PhysicalDevice& dev) {
    auto qfps = dev.getQueueFamilyProperties();
    for (uint32_t i = 0; i < qfps.size(); ++i) {
        if ((qfps[i].queueFlags & vk::QueueFlagBits::eSparseBinding) &&
            (qfps[i].queueFlags & vk::QueueFlagBits::eTransfer)) {
            return i;
        }
    }
    throw std::runtime_error("queue family vanished after device pick");
}

uint32_t find_host_visible_memory_type(const vk::raii::PhysicalDevice& dev) {
    auto props = dev.getMemoryProperties();
    auto needed = vk::MemoryPropertyFlagBits::eHostVisible
                | vk::MemoryPropertyFlagBits::eHostCoherent;
    for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
        if ((props.memoryTypes[i].propertyFlags & needed) == needed) return i;
    }
    throw std::runtime_error("no host-visible coherent memory type");
}

vk::raii::Device make_device(const vk::raii::PhysicalDevice& phys, uint32_t qf) {
    float prio = 1.0f;
    vk::DeviceQueueCreateInfo q{
        .queueFamilyIndex = qf,
        .queueCount = 1,
        .pQueuePriorities = &prio,
    };
    vk::PhysicalDeviceFeatures features{
        .sparseBinding = vk::True,
        .sparseResidencyImage2D = vk::True,
    };
    return vk::raii::Device{
        phys,
        vk::DeviceCreateInfo{
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &q,
            .pEnabledFeatures = &features,
        },
    };
}

vk::raii::CommandPool make_command_pool(const vk::raii::Device& dev, uint32_t qf) {
    return vk::raii::CommandPool{
        dev,
        vk::CommandPoolCreateInfo{
            .flags = vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
            .queueFamilyIndex = qf,
        },
    };
}

vk::raii::CommandBuffer make_cmd_buffer(const vk::raii::Device& dev,
                                        const vk::raii::CommandPool& pool) {
    auto bufs = dev.allocateCommandBuffers(vk::CommandBufferAllocateInfo{
        .commandPool = *pool,
        .level = vk::CommandBufferLevel::ePrimary,
        .commandBufferCount = 1,
    });
    return std::move(bufs.front());
}

vk::raii::Image make_sparse_image(const vk::raii::Device& dev) {
    return vk::raii::Image{
        dev,
        vk::ImageCreateInfo{
            .flags = vk::ImageCreateFlagBits::eSparseBinding
                   | vk::ImageCreateFlagBits::eSparseResidency,
            .imageType = vk::ImageType::e2D,
            .format = vk::Format::eR8Uint,
            .extent = { .width = kImageExtent, .height = kImageExtent, .depth = 1 },
            .mipLevels = kMipLevels,
            .arrayLayers = 1,
            .samples = vk::SampleCountFlagBits::e1,
            .tiling = vk::ImageTiling::eOptimal,
            .usage = vk::ImageUsageFlagBits::eTransferSrc
                   | vk::ImageUsageFlagBits::eTransferDst,
            .sharingMode = vk::SharingMode::eExclusive,
            .initialLayout = vk::ImageLayout::eUndefined,
        },
    };
}

} // namespace

VulkanCtx::VulkanCtx()
    : context_(),
      instance_(make_instance(context_)),
      physical_device_(pick_physical(instance_)),
      queue_family_(find_queue_family(physical_device_)),
      host_visible_memory_type_(find_host_visible_memory_type(physical_device_)),
      device_(make_device(physical_device_, queue_family_)),
      queue_(device_, queue_family_, 0),
      command_pool_(make_command_pool(device_, queue_family_)),
      cmd_buffer_(make_cmd_buffer(device_, command_pool_)),
      image_(make_sparse_image(device_))
{
    submit_oneshot([this](vk::raii::CommandBuffer& cmd) {
        vk::ImageMemoryBarrier barrier{
            .srcAccessMask = {},
            .dstAccessMask = vk::AccessFlagBits::eTransferRead
                           | vk::AccessFlagBits::eTransferWrite,
            .oldLayout = vk::ImageLayout::eUndefined,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = vk::QueueFamilyIgnored,
            .dstQueueFamilyIndex = vk::QueueFamilyIgnored,
            .image = *image_,
            .subresourceRange = {
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .baseMipLevel = 0,
                .levelCount = kMipLevels,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        };
        cmd.pipelineBarrier(
            vk::PipelineStageFlagBits::eTopOfPipe,
            vk::PipelineStageFlagBits::eTransfer,
            {}, {}, {}, barrier);
    });
}

} // namespace vkfs::vulkan
