#pragma once

#include <vulkan/vulkan_core.h>

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <sys/types.h>

namespace vkfs::block {

constexpr uint16_t kSignature = 0x8008;
constexpr size_t   kBlockSize = 0x10000;
constexpr int      kMaxFds    = 1024;
constexpr size_t   kPathMax   = 512;
// sentinel for next_lfs_block. valid child indices are 0..3
constexpr uint8_t  kLfsLeaf   = 4;

enum class FileFlags : uint8_t {
    None = 0,
    Sync = 1 << 0,
    Dsync = 1 << 1,
    Append = 1 << 2,
    Read = 1 << 3,
    Write = 1 << 4,
};
constexpr FileFlags operator|(FileFlags a, FileFlags b) {
    return FileFlags(uint8_t(a) | uint8_t(b));
}
constexpr FileFlags& operator|=(FileFlags& a, FileFlags b) { return a = a | b; }
constexpr bool has_flag(FileFlags flags, FileFlags bits) {
    return (uint8_t(flags) & uint8_t(bits)) != 0;
}

// stored at offset 0 of every occupied tile in the sparse image
struct Header {
    uint16_t signature;
    VkDeviceMemory memory_handle;
    size_t size;
    mode_t mode;
    uid_t uid;
    gid_t gid;
    timespec atime;
    timespec mtime;
    timespec ctime;
    uint8_t nlink;
    uint8_t next_lfs_block;
};

} // namespace vkfs::block
