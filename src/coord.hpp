#pragma once

#include <cstdint>
#include <string_view>

namespace vkfs::block {

// the filesystem is one big sparse vulkan image, 16384 wide with 15 mip
// levels, divided into 256x256 tiles. mip 0 has 64x64 tiles, mip m has
// (64 / 2^m) tiles per side. each file lives in one tile at a (mip, x, y)
// chosen by hashing its path. the first 96 bytes of every occupied tile
// hold a Header, the remaining 65440 bytes are the file payload. files
// larger than one tile chain into smaller mip child tiles via an lfs
// pointer in the header, so the per path size ceiling is bounded by the
// hashed mip.
struct Coord {
    uint8_t mip;
    uint8_t block_x;
    uint8_t block_y;
};

// 16-bit inode packs as mmmmxxxxxxyyyyyy
constexpr uint16_t coord_ino(Coord c) {
    return uint16_t((c.block_y & 0x3f) | ((c.block_x & 0x3f) << 6) | ((c.mip & 0xf) << 12));
}
constexpr Coord ino_coord(uint16_t ino) {
    return {
        .mip = uint8_t((ino >> 12) & 0xf),
        .block_x = uint8_t((ino >> 6) & 0x3f),
        .block_y = uint8_t(ino & 0x3f),
    };
}

Coord path_coord(std::string_view path);

struct PathParts {
    std::string_view parent;
    std::string_view name;
};
PathParts split_path(std::string_view path);

} // namespace vkfs::block
