#pragma once

#include "coord.hpp"
#include "header.hpp"
#include "vulkan_ctx.hpp"

#include <cstddef>
#include <optional>
#include <span>

namespace vkfs::block {

// staging buffer for one tile's worth of file data
struct Block {
    vk::raii::Image image;
    vk::raii::DeviceMemory memory;
    int16_t lfs_fd = -1;
    FileFlags flags = FileFlags::None;
};

Block create_block(vulkan::VulkanCtx& vk);

VkDeviceMemory alloc_and_bind(vulkan::VulkanCtx& vk, Coord coord);
void unbind_and_free(vulkan::VulkanCtx& vk, Coord coord, VkDeviceMemory mem);

// load or store one tile via image-to-image copy. the staging Block is the
// host-visible scratch buffer we read out of and write through
void read_coord(vulkan::VulkanCtx& vk, Coord coord, const Block& dst);
void write_coord(vulkan::VulkanCtx& vk, Coord coord, const Block& src);

void read_file(vulkan::VulkanCtx& vk, const Block& b, std::span<std::byte> dst, size_t offset);
void write_file(vulkan::VulkanCtx& vk, const Block& b, std::span<const std::byte> src, size_t offset);

Header read_header(vulkan::VulkanCtx& vk, const Block& staging, Coord coord);
void write_header(vulkan::VulkanCtx& vk, const Block& staging, Coord coord, const Header& h);

std::optional<Coord> child_coord(Coord parent, uint8_t child_idx);
// scan the four child tiles of coord, return the first whose Header
// signature is unset. used by place_lfs_block to grow a file's chain
std::optional<uint8_t> find_open_lfs_block(vulkan::VulkanCtx& vk, Coord coord, const Block& staging);

constexpr uint32_t num_blocks(size_t size) {
    auto n = (size + kBlockSize - sizeof(Header) - 1) / (kBlockSize - sizeof(Header));
    return n > 0 ? uint32_t(n) : 1;
}

} // namespace vkfs::block
