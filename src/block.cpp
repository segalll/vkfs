#include "block.hpp"

#include <cstring>

namespace vkfs::block {

namespace {

constexpr uint32_t kBlockExtent = 256;

vk::raii::Image make_block_image(const vk::raii::Device& dev) {
    return vk::raii::Image{
        dev,
        vk::ImageCreateInfo{
            .imageType = vk::ImageType::e2D,
            .format = vk::Format::eR8Uint,
            .extent = { .width = kBlockExtent, .height = kBlockExtent, .depth = 1 },
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = vk::SampleCountFlagBits::e1,
            .tiling = vk::ImageTiling::eLinear,
            .usage = vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst,
            .sharingMode = vk::SharingMode::eExclusive,
            .initialLayout = vk::ImageLayout::eUndefined,
        },
    };
}

vk::SparseImageMemoryBind sparse_bind(Coord coord, VkDeviceMemory mem) {
    return {
        .subresource = {
            .aspectMask = vk::ImageAspectFlagBits::eColor,
            .mipLevel = coord.mip,
            .arrayLayer = 0,
        },
        .offset = { .x = int32_t(kBlockExtent * coord.block_x),
                    .y = int32_t(kBlockExtent * coord.block_y), .z = 0 },
        .extent = { .width = kBlockExtent, .height = kBlockExtent, .depth = 1 },
        .memory = mem,
        .memoryOffset = 0,
    };
}

void submit_sparse_bind(vulkan::VulkanCtx& vk, vk::SparseImageMemoryBind& bind) {
    vk::SparseImageMemoryBindInfo image_bind{
        .image = *vk.image(),
        .bindCount = 1,
        .pBinds = &bind,
    };
    vk.queue().bindSparse(vk::BindSparseInfo{
        .imageBindCount = 1,
        .pImageBinds = &image_bind,
    }, nullptr);
    vk.queue().waitIdle();
}

} // namespace

Block create_block(vulkan::VulkanCtx& vk) {
    Block b{
        .image = make_block_image(vk.device()),
        .memory = vk::raii::DeviceMemory{
            vk.device(),
            vk::MemoryAllocateInfo{
                .allocationSize = kBlockSize,
                .memoryTypeIndex = vk.host_visible_memory_type(),
            },
        },
    };
    b.image.bindMemory(*b.memory, 0);

    vk.submit_oneshot([&](vk::raii::CommandBuffer& cmd) {
        vk::ImageMemoryBarrier barrier{
            .srcAccessMask = {},
            .dstAccessMask = vk::AccessFlagBits::eTransferRead | vk::AccessFlagBits::eTransferWrite,
            .oldLayout = vk::ImageLayout::eUndefined,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = vk::QueueFamilyIgnored,
            .dstQueueFamilyIndex = vk::QueueFamilyIgnored,
            .image = *b.image,
            .subresourceRange = {
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .baseMipLevel = 0, .levelCount = 1,
                .baseArrayLayer = 0, .layerCount = 1,
            },
        };
        cmd.pipelineBarrier(
            vk::PipelineStageFlagBits::eTopOfPipe,
            vk::PipelineStageFlagBits::eTransfer,
            {}, {}, {}, barrier);
    });
    return b;
}

// returns raw memory rather than raii as ownership lives in vulkan image,
// and destruction is handled by unbind_and_free()
VkDeviceMemory alloc_and_bind(vulkan::VulkanCtx& vk, Coord coord) {
    VkMemoryAllocateInfo info{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = nullptr,
        .allocationSize = kBlockSize,
        .memoryTypeIndex = vk.host_visible_memory_type(),
    };
    VkDeviceMemory mem = VK_NULL_HANDLE;
    if (vkAllocateMemory(*vk.device(), &info, nullptr, &mem) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    auto bind = sparse_bind(coord, mem);
    submit_sparse_bind(vk, bind);
    return mem;
}

void unbind_and_free(vulkan::VulkanCtx& vk, Coord coord, VkDeviceMemory mem) {
    auto bind = sparse_bind(coord, VK_NULL_HANDLE);
    submit_sparse_bind(vk, bind);
    vkFreeMemory(*vk.device(), mem, nullptr);
}

void read_coord(vulkan::VulkanCtx& vk, Coord coord, const Block& dst) {
    vk.submit_oneshot([&](vk::raii::CommandBuffer& cmd) {
        vk::ImageCopy copy{
            .srcSubresource = {
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = coord.mip,
                .baseArrayLayer = 0, .layerCount = 1,
            },
            .srcOffset = { .x = int32_t(kBlockExtent * coord.block_x),
                           .y = int32_t(kBlockExtent * coord.block_y), .z = 0 },
            .dstSubresource = {
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = 0, .layerCount = 1,
            },
            .dstOffset = {},
            .extent = { .width = kBlockExtent, .height = kBlockExtent, .depth = 1 },
        };
        cmd.copyImage(*vk.image(), vk::ImageLayout::eGeneral,
                      *dst.image, vk::ImageLayout::eGeneral, copy);
    });
}

void write_coord(vulkan::VulkanCtx& vk, Coord coord, const Block& src) {
    vk.submit_oneshot([&](vk::raii::CommandBuffer& cmd) {
        vk::ImageCopy copy{
            .srcSubresource = {
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = 0, .layerCount = 1,
            },
            .srcOffset = {},
            .dstSubresource = {
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = coord.mip,
                .baseArrayLayer = 0, .layerCount = 1,
            },
            .dstOffset = { .x = int32_t(kBlockExtent * coord.block_x),
                           .y = int32_t(kBlockExtent * coord.block_y), .z = 0 },
            .extent = { .width = kBlockExtent, .height = kBlockExtent, .depth = 1 },
        };
        cmd.copyImage(*src.image, vk::ImageLayout::eGeneral,
                      *vk.image(), vk::ImageLayout::eGeneral, copy);
    });
}

void read_file(vulkan::VulkanCtx&, const Block& b, std::span<std::byte> dst, size_t offset) {
    void* p = b.memory.mapMemory(offset, dst.size());
    std::memcpy(dst.data(), p, dst.size());
    b.memory.unmapMemory();
}

void write_file(vulkan::VulkanCtx&, const Block& b, std::span<const std::byte> src, size_t offset) {
    void* p = b.memory.mapMemory(offset, src.size());
    std::memcpy(p, src.data(), src.size());
    b.memory.unmapMemory();
}

Header read_header(vulkan::VulkanCtx& vk, const Block& staging, Coord coord) {
    read_coord(vk, coord, staging);
    Header h{};
    read_file(vk, staging, std::as_writable_bytes(std::span{&h, 1}), 0);
    return h;
}

void write_header(vulkan::VulkanCtx& vk, const Block& staging, Coord coord, const Header& h) {
    write_file(vk, staging, std::as_bytes(std::span{&h, 1}), 0);
    write_coord(vk, coord, staging);
}

std::optional<Coord> child_coord(Coord parent, uint8_t child_idx) {
    if (parent.mip == 0 || child_idx >= 4) return std::nullopt;
    return Coord{
        .mip = uint8_t(parent.mip - 1),
        .block_x = uint8_t(parent.block_x * 2 + (child_idx & 1)),
        .block_y = uint8_t(parent.block_y * 2 + ((child_idx & 2) >> 1)),
    };
}

std::optional<uint8_t> find_open_lfs_block(vulkan::VulkanCtx& vk, Coord coord, const Block& staging) {
    for (uint8_t i = 0; i < 4; ++i) {
        auto child = child_coord(coord, i);
        if (!child) return std::nullopt;
        if (read_header(vk, staging, *child).signature != kSignature) return i;
    }
    return std::nullopt;
}

} // namespace vkfs::block
