#pragma once

#include "block.hpp"
#include "coord.hpp"
#include "header.hpp"
#include "vulkan_ctx.hpp"

#include <fuse3/fuse.h>
#include <sys/stat.h>

#include <array>
#include <expected>
#include <optional>
#include <string_view>

namespace vkfs {

class FsState {
public:
    FsState();

    void init();

    int getattr(std::string_view path, struct stat* sb, fuse_file_info* fi);
    int mknod(std::string_view path, mode_t mode, dev_t dev);
    int mkdir(std::string_view path, mode_t mode);
    int rmdir(std::string_view path);
    int link(std::string_view path, std::string_view newpath);
    int unlink(std::string_view path);
    int rename(std::string_view path, std::string_view newpath, unsigned int flags);
    int chmod(std::string_view path, mode_t mode, fuse_file_info* fi);
    int chown(std::string_view path, uid_t uid, gid_t gid, fuse_file_info* fi);
    int utimens(std::string_view path, const timespec tv[2], fuse_file_info* fi);
    int truncate(std::string_view path, off_t size, fuse_file_info* fi);
    int open(std::string_view path, fuse_file_info* fi);
    int read(char* buf, size_t size, off_t offset, fuse_file_info* fi);
    int write(std::string_view path, const char* buf, size_t size, off_t offset, fuse_file_info* fi);
    int release(fuse_file_info* fi);
    int fsync(std::string_view path, int datasync, fuse_file_info* fi);
    int flush(std::string_view path, fuse_file_info* fi);
    int opendir(std::string_view path, fuse_file_info* fi);
    int readdir(void* buf, fuse_fill_dir_t filler, fuse_file_info* fi);
    int releasedir(fuse_file_info* fi);

    static FsState& current() {
        return *static_cast<FsState*>(fuse_get_context()->private_data);
    }

private:
    std::expected<block::Coord, int> resolve_path(std::string_view path);
    int next_open_fd();
    int place_lfs_block(block::Coord& coord, int fd);

    vulkan::VulkanCtx vk_;
    std::optional<block::Block> staging_;
    std::array<std::optional<block::Block>, block::kMaxFds> files_;
};

} // namespace vkfs
