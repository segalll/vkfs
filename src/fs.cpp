#include "fs.hpp"

#include "dir.hpp"

#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>

#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE 1
#endif
#ifndef RENAME_EXCHANGE
#define RENAME_EXCHANGE 2
#endif

namespace vkfs {

namespace {

using DirData = std::array<std::byte, block::kBlockSize - sizeof(block::Header)>;

std::span<std::byte> as_bytes_mut(block::Header& h) {
    return std::as_writable_bytes(std::span{&h, 1});
}
std::span<const std::byte> as_bytes_ro(const block::Header& h) {
    return std::as_bytes(std::span{&h, 1});
}

} // namespace

FsState::FsState() {
    staging_.emplace(block::create_block(vk_));
}

// runs once per mount. seeds the root directory and demo flag file.
// uid/gid are temporarily faked so root is owned by the mounting user
// while the flag file is owned by uid 0
void FsState::init() {
    auto* ctx = fuse_get_context();
    auto saved_uid = ctx->uid;
    auto saved_gid = ctx->gid;

    ctx->uid = ::geteuid();
    ctx->gid = ::getegid();
    mkdir("/", 0755);
    mkdir("/quandale", 0755);

    ctx->uid = 0;
    ctx->gid = 0;
    mknod("/quandale/flag.txt", S_IFREG | 0640, 0);
    fuse_file_info fi{};
    fi.flags = O_WRONLY;
    open("/quandale/flag.txt", &fi);
    const char* flag = "UMDCTF{test_flag}";
    write("/quandale/flag.txt", flag, std::strlen(flag), 0, &fi);
    flush("/quandale/flag.txt", &fi);
    release(&fi);

    ctx->uid = saved_uid;
    ctx->gid = saved_gid;
}

std::expected<block::Coord, int> FsState::resolve_path(std::string_view path) {
    if (path == "/") return block::path_coord(path);

    auto parts = block::split_path(path);
    auto pcoord = block::path_coord(parts.parent);

    DirData data;
    block::read_coord(vk_, pcoord, *staging_);
    block::read_file(vk_, *staging_, std::span<std::byte>{data}, sizeof(block::Header));

    auto e = dir::find_dirent(data, parts.name);
    if (!e) return std::unexpected(-ENOENT);
    return block::ino_coord(e->ino);
}

int FsState::next_open_fd() {
    for (int i = 0; i < block::kMaxFds; ++i) {
        if (!files_[i]) return i;
    }
    return -1;
}

// extend a file's chain by one tile. updates the parent's next_lfs_block
// on disk. for an open file this also allocates a new in-memory Block and links
// it via lfs_fd so subsequent ops see the new tail
int FsState::place_lfs_block(block::Coord& coord, int fd) {
    auto& parent = (fd == -1) ? *staging_ : *files_[fd];

    auto child = block::find_open_lfs_block(vk_, coord, *staging_);
    if (!child) return -1;
    coord = *block::child_coord(coord, *child);
    auto memory = block::alloc_and_bind(vk_, coord);
    if (memory == VK_NULL_HANDLE) return -1;

    block::Header h{};
    block::read_file(vk_, parent, as_bytes_mut(h), 0);
    h.next_lfs_block = *child;
    block::write_file(vk_, parent, as_bytes_ro(h), 0);

    if (fd == -1) return 0;

    int new_fd = next_open_fd();
    if (new_fd < 0) return -1;
    files_[new_fd].emplace(block::create_block(vk_));
    files_[new_fd]->flags = files_[fd]->flags;
    files_[fd]->lfs_fd = int16_t(new_fd);

    block::Header child_h = block::read_header(vk_, *staging_, coord);
    child_h.signature = block::kSignature;
    child_h.memory_handle = memory;
    child_h.next_lfs_block = block::kLfsLeaf;
    block::write_file(vk_, *files_[new_fd], as_bytes_ro(child_h), 0);
    return 0;
}

int FsState::getattr(std::string_view path, struct stat* sb, fuse_file_info*) {
    auto coord = resolve_path(path);
    if (!coord) return coord.error();

    auto h = block::read_header(vk_, *staging_, *coord);
    *sb = {};
    sb->st_ino = block::coord_ino(*coord);
    sb->st_mode = h.mode;
    sb->st_nlink = h.nlink;
    sb->st_uid = h.uid;
    sb->st_gid = h.gid;
    sb->st_atime = h.atime.tv_sec;
    sb->st_mtime = h.mtime.tv_sec;
    sb->st_ctime = h.ctime.tv_sec;
    sb->st_size = h.size;
    sb->st_blocks = block::num_blocks(h.size) * block::kBlockSize / 512;
    return 0;
}

int FsState::mknod(std::string_view path, mode_t mode, dev_t) {
    auto* ctx = fuse_get_context();
    if (S_ISBLK(mode) || S_ISCHR(mode) || S_ISFIFO(mode) || S_ISSOCK(mode)) {
        return -EPERM;
    }

    auto parts = block::split_path(path);
    auto coord = block::path_coord(path);
    auto memory = block::alloc_and_bind(vk_, coord);
    if (memory == VK_NULL_HANDLE) return -ENOSPC;

    timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    block::Header h{
        .signature = block::kSignature,
        .memory_handle = memory,
        .size = 0,
        .mode = mode & ~ctx->umask,
        .uid = ctx->uid,
        .gid = ctx->gid,
        .atime = now,
        .mtime = now,
        .ctime = now,
        .nlink = 1,
        .next_lfs_block = block::kLfsLeaf,
    };
    block::write_file(vk_, *staging_, as_bytes_ro(h), 0);
    block::write_coord(vk_, coord, *staging_);

    auto pcoord = block::path_coord(parts.parent);
    DirData parent_data;
    block::read_coord(vk_, pcoord, *staging_);
    block::read_file(vk_, *staging_, std::span<std::byte>{parent_data}, sizeof(block::Header));

    if (!dir::place_dirent(parent_data, parts.name, block::coord_ino(coord))) return -ENOSPC;

    block::write_file(vk_, *staging_, std::span<const std::byte>{parent_data}, sizeof(block::Header));
    block::write_coord(vk_, pcoord, *staging_);
    return 0;
}

int FsState::mkdir(std::string_view path, mode_t mode) {
    auto* ctx = fuse_get_context();
    auto parts = block::split_path(path);

    auto coord = block::path_coord(path);
    auto memory = block::alloc_and_bind(vk_, coord);
    if (memory == VK_NULL_HANDLE) return -ENOSPC;

    timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    mode |= S_IFDIR;
    block::Header h{
        .signature = block::kSignature,
        .memory_handle = memory,
        .size = block::kBlockSize,
        .mode = mode & ~ctx->umask,
        .uid = ctx->uid,
        .gid = ctx->gid,
        .atime = now,
        .mtime = now,
        .ctime = now,
        .nlink = 1,
        .next_lfs_block = block::kLfsLeaf,
    };
    block::write_file(vk_, *staging_, as_bytes_ro(h), 0);

    DirData empty{};
    block::write_file(vk_, *staging_, std::span<const std::byte>{empty}, sizeof(block::Header));
    block::write_coord(vk_, coord, *staging_);

    if (path == "/") return 0;

    auto pcoord = block::path_coord(parts.parent);
    DirData parent_data;
    block::read_coord(vk_, pcoord, *staging_);
    block::read_file(vk_, *staging_, std::span<std::byte>{parent_data}, sizeof(block::Header));

    if (!dir::place_dirent(parent_data, parts.name, block::coord_ino(coord))) return -ENOSPC;

    block::write_file(vk_, *staging_, std::span<const std::byte>{parent_data}, sizeof(block::Header));
    block::write_coord(vk_, pcoord, *staging_);
    return 0;
}

int FsState::rmdir(std::string_view path) {
    if (path == "/") return -EBUSY;

    auto parts = block::split_path(path);
    auto coord = block::path_coord(path);
    auto h = block::read_header(vk_, *staging_, coord);

    DirData data;
    block::read_file(vk_, *staging_, std::span<std::byte>{data}, sizeof(block::Header));

    bool empty = true;
    dir::for_each_dirent(data, [&](dir::Dirent e) {
        if (e.name.empty()) return false;
        empty = false;
        return false;
    });
    if (!empty) return -ENOTEMPTY;

    block::unbind_and_free(vk_, coord, h.memory_handle);

    auto pcoord = block::path_coord(parts.parent);
    DirData parent_data;
    block::read_coord(vk_, pcoord, *staging_);
    block::read_file(vk_, *staging_, std::span<std::byte>{parent_data}, sizeof(block::Header));

    auto entry = dir::find_dirent(parent_data, parts.name);
    if (!entry) return -ENOENT;
    dir::remove_dirent(parent_data, *entry);

    block::write_file(vk_, *staging_, std::span<const std::byte>{parent_data}, sizeof(block::Header));
    block::write_coord(vk_, pcoord, *staging_);
    return 0;
}

int FsState::link(std::string_view path, std::string_view newpath) {
    auto newparts = block::split_path(newpath);
    auto newpcoord = block::path_coord(newparts.parent);

    DirData parent_data;
    block::read_coord(vk_, newpcoord, *staging_);
    block::read_file(vk_, *staging_, std::span<std::byte>{parent_data}, sizeof(block::Header));

    auto coord = resolve_path(path);
    if (!coord) return coord.error();

    if (!dir::place_dirent(parent_data, newparts.name, block::coord_ino(*coord))) return -ENOSPC;

    block::write_file(vk_, *staging_, std::span<const std::byte>{parent_data}, sizeof(block::Header));
    block::write_coord(vk_, newpcoord, *staging_);

    auto h = block::read_header(vk_, *staging_, *coord);
    h.nlink++;
    block::write_header(vk_, *staging_, *coord, h);
    return 0;
}

int FsState::unlink(std::string_view path) {
    auto parts = block::split_path(path);
    auto pcoord = block::path_coord(parts.parent);

    DirData parent_data;
    block::read_coord(vk_, pcoord, *staging_);
    block::read_file(vk_, *staging_, std::span<std::byte>{parent_data}, sizeof(block::Header));

    auto entry = dir::find_dirent(parent_data, parts.name);
    if (!entry) return -ENOENT;

    uint16_t ino = entry->ino;
    dir::remove_dirent(parent_data, *entry);

    block::write_file(vk_, *staging_, std::span<const std::byte>{parent_data}, sizeof(block::Header));
    block::write_coord(vk_, pcoord, *staging_);

    auto coord = block::ino_coord(ino);
    auto h = block::read_header(vk_, *staging_, coord);
    h.nlink--;
    if (h.nlink == 0) {
        block::unbind_and_free(vk_, coord, h.memory_handle);
    } else {
        block::write_header(vk_, *staging_, coord, h);
    }
    return 0;
}

int FsState::rename(std::string_view path, std::string_view newpath, unsigned int flags) {
    auto parts = block::split_path(path);
    auto newparts = block::split_path(newpath);

    auto pcoord = block::path_coord(parts.parent);
    auto newpcoord = block::path_coord(newparts.parent);

    DirData parent_data;
    DirData newparent_data;
    block::read_coord(vk_, pcoord, *staging_);
    block::read_file(vk_, *staging_, std::span<std::byte>{parent_data}, sizeof(block::Header));

    bool same_parent = (parts.parent == newparts.parent);
    if (!same_parent) {
        block::read_coord(vk_, newpcoord, *staging_);
        block::read_file(vk_, *staging_, std::span<std::byte>{newparent_data}, sizeof(block::Header));
    }
    DirData& second = same_parent ? parent_data : newparent_data;

    auto entry = dir::find_dirent(parent_data, parts.name);
    if (!entry) return -ENOENT;
    uint16_t ino = entry->ino;

    if (flags == RENAME_EXCHANGE) {
        auto newentry = dir::find_dirent(second, newparts.name);
        if (!newentry) return -ENOENT;
        uint16_t newino = newentry->ino;
        std::memcpy(parent_data.data() + entry->offset, &newino, sizeof(newino));
        std::memcpy(second.data() + newentry->offset, &ino, sizeof(ino));
    } else {
        dir::remove_dirent(parent_data, *entry);
        if (auto newentry = dir::find_dirent(second, newparts.name)) {
            uint16_t old_ino = newentry->ino;
            dir::remove_dirent(second, *newentry);

            auto oldcoord = block::ino_coord(old_ino);
            auto oldh = block::read_header(vk_, *staging_, oldcoord);
            oldh.nlink--;
            if (oldh.nlink == 0) {
                block::unbind_and_free(vk_, oldcoord, oldh.memory_handle);
            } else {
                block::write_header(vk_, *staging_, oldcoord, oldh);
            }
        }
        if (!dir::place_dirent(second, newparts.name, ino)) return -ENOSPC;
    }

    block::read_coord(vk_, pcoord, *staging_);
    block::write_file(vk_, *staging_, std::span<const std::byte>{parent_data}, sizeof(block::Header));
    block::write_coord(vk_, pcoord, *staging_);
    if (!same_parent) {
        block::read_coord(vk_, newpcoord, *staging_);
        block::write_file(vk_, *staging_, std::span<const std::byte>{newparent_data}, sizeof(block::Header));
        block::write_coord(vk_, newpcoord, *staging_);
    }
    return 0;
}

int FsState::chmod(std::string_view path, mode_t mode, fuse_file_info* fi) {
    auto coord = resolve_path(path);
    if (!coord) return coord.error();

    auto& tile = fi ? *files_[fi->fh] : *staging_;
    if (!fi) block::read_coord(vk_, *coord, tile);

    block::Header h{};
    block::read_file(vk_, tile, as_bytes_mut(h), 0);
    h.mode = mode;
    block::write_file(vk_, tile, as_bytes_ro(h), 0);

    if (!fi || block::has_flag(files_[fi->fh]->flags, block::FileFlags::Sync)) {
        block::write_coord(vk_, *coord, tile);
    }
    return 0;
}

int FsState::chown(std::string_view path, uid_t uid, gid_t gid, fuse_file_info* fi) {
    auto coord = resolve_path(path);
    if (!coord) return coord.error();

    auto& tile = fi ? *files_[fi->fh] : *staging_;
    if (!fi) block::read_coord(vk_, *coord, tile);

    block::Header h{};
    block::read_file(vk_, tile, as_bytes_mut(h), 0);
    if (uid != uid_t(-1)) h.uid = uid;
    if (gid != gid_t(-1)) h.gid = gid;
    block::write_file(vk_, tile, as_bytes_ro(h), 0);

    if (!fi || block::has_flag(files_[fi->fh]->flags, block::FileFlags::Sync)) {
        block::write_coord(vk_, *coord, tile);
    }
    return 0;
}

int FsState::utimens(std::string_view path, const timespec tv[2], fuse_file_info* fi) {
    auto coord = resolve_path(path);
    if (!coord) return coord.error();

    auto& tile = fi ? *files_[fi->fh] : *staging_;
    if (!fi) block::read_coord(vk_, *coord, tile);

    block::Header h{};
    block::read_file(vk_, tile, as_bytes_mut(h), 0);

    timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    if (tv[0].tv_nsec == UTIME_NOW) h.atime = now;
    else if (tv[0].tv_nsec != UTIME_OMIT) h.atime = tv[0];
    if (tv[1].tv_nsec == UTIME_NOW) h.mtime = now;
    else if (tv[1].tv_nsec != UTIME_OMIT) h.mtime = tv[1];
    h.ctime = now;
    block::write_file(vk_, tile, as_bytes_ro(h), 0);

    if (!fi || block::has_flag(files_[fi->fh]->flags, block::FileFlags::Sync)) {
        block::write_coord(vk_, *coord, tile);
    }
    return 0;
}

int FsState::fsync(std::string_view path, int datasync, fuse_file_info* fi) {
    auto coord = resolve_path(path);
    if (!coord) return -ENOENT;

    int fd = int(fi->fh);
    block::Coord c = *coord;
    while (true) {
        auto& tile = *files_[fd];
        if (datasync) {
            block::read_coord(vk_, c, *staging_);
            block::Header dirty{};
            block::read_file(vk_, tile, as_bytes_mut(dirty), 0);
            block::Header clean{};
            block::read_file(vk_, *staging_, as_bytes_mut(clean), 0);
            block::write_file(vk_, tile, as_bytes_ro(clean), 0);
            block::write_coord(vk_, c, tile);
            block::write_file(vk_, tile, as_bytes_ro(dirty), 0);
        } else {
            block::write_coord(vk_, c, tile);
        }

        if (tile.lfs_fd == -1) break;
        block::Header h{};
        block::read_file(vk_, tile, as_bytes_mut(h), 0);
        auto next = block::child_coord(c, h.next_lfs_block);
        if (!next) break;
        c = *next;
        fd = tile.lfs_fd;
    }
    return 0;
}

int FsState::flush(std::string_view path, fuse_file_info* fi) {
    return fsync(path, 0, fi);
}

int FsState::open(std::string_view path, fuse_file_info* fi) {
    int fd = next_open_fd();
    if (fd < 0) return -ENFILE;

    files_[fd].emplace(block::create_block(vk_));
    auto& tile = *files_[fd];

    if (fi->flags & O_SYNC) tile.flags = block::FileFlags::Sync;
    else if (fi->flags & O_DSYNC) tile.flags = block::FileFlags::Dsync;
    if (fi->flags & O_APPEND) tile.flags |= block::FileFlags::Append;
    if (fi->flags & O_WRONLY) {
        tile.flags |= block::FileFlags::Write;
    } else {
        tile.flags |= block::FileFlags::Read;
        if (fi->flags & O_RDWR) tile.flags |= block::FileFlags::Write;
    }

    auto coord = resolve_path(path);
    if (!coord) return coord.error();
    fi->fh = uint64_t(fd);

    block::Coord c = *coord;
    int curr = fd;
    while (true) {
        block::read_coord(vk_, c, *files_[curr]);
        block::Header h{};
        block::read_file(vk_, *files_[curr], as_bytes_mut(h), 0);
        auto next = block::child_coord(c, h.next_lfs_block);
        if (!next) break;
        c = *next;

        int next_fd = next_open_fd();
        if (next_fd < 0) return -ENFILE;
        files_[next_fd].emplace(block::create_block(vk_));
        files_[next_fd]->flags = files_[curr]->flags;
        files_[curr]->lfs_fd = int16_t(next_fd);
        curr = next_fd;
    }
    return 0;
}

int FsState::read(char* buf, size_t size, off_t offset, fuse_file_info* fi) {
    auto* tile = &*files_[fi->fh];
    if (!block::has_flag(tile->flags, block::FileFlags::Read)) return -EPERM;

    size_t off = size_t(offset) + sizeof(block::Header);
    while (off >= block::kBlockSize) {
        if (tile->lfs_fd == -1) return 0;
        tile = &*files_[tile->lfs_fd];
        off -= block::kBlockSize - sizeof(block::Header);
    }

    size_t total = 0;
    while (size > 0) {
        size_t to_read = size;
        if (to_read + off > block::kBlockSize) to_read = block::kBlockSize - off;
        std::span<std::byte> dst{reinterpret_cast<std::byte*>(buf + total), to_read};
        block::read_file(vk_, *tile, dst, off);
        size -= to_read;
        total += to_read;
        if (tile->lfs_fd == -1) return int(total);
        tile = &*files_[tile->lfs_fd];
        off = sizeof(block::Header);
    }
    return int(total);
}

int FsState::write(std::string_view path, const char* buf, size_t size, off_t offset, fuse_file_info* fi) {
    int fd = int(fi->fh);
    if (!block::has_flag(files_[fd]->flags, block::FileFlags::Write)) return -EPERM;

    block::Header h{};
    block::read_file(vk_, *files_[fd], as_bytes_mut(h), 0);
    if (block::has_flag(files_[fd]->flags, block::FileFlags::Append)) offset = h.size;

    auto coord = resolve_path(path);
    if (!coord) return -ENOENT;
    block::Coord c = *coord;

    size_t original_offset = size_t(offset);
    size_t off = original_offset + sizeof(block::Header);
    size_t written = 0;
    int curr = fd;

    // walk the chain a tile at a time. at each step we either descend into an
    // existing child (with next_lfs_block set), or extend with a new tile, or stop
    // because we hit mip 0 and can't go deeper
    while (size > 0) {
        if (off < block::kBlockSize) {
            size_t writing = size;
            if (writing + off > block::kBlockSize) writing = block::kBlockSize - off;
            std::span<const std::byte> src{reinterpret_cast<const std::byte*>(buf + written), writing};
            block::write_file(vk_, *files_[curr], src, off);
            size -= writing;
            written += writing;
        }
        if (size == 0 || c.mip == 0) break;

        auto next = block::child_coord(c, h.next_lfs_block);
        if (next) {
            c = *next;
            off -= block::kBlockSize - sizeof(block::Header);
        } else if (place_lfs_block(c, curr) < 0) {
            break;
        } else {
            off = sizeof(block::Header);
        }
        curr = files_[curr]->lfs_fd;
        block::read_file(vk_, *files_[curr], as_bytes_mut(h), 0);
    }

    timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    block::read_file(vk_, *files_[fd], as_bytes_mut(h), 0);
    h.size = original_offset + written;
    h.atime = now;
    h.mtime = now;
    h.ctime = now;
    block::write_file(vk_, *files_[fd], as_bytes_ro(h), 0);

    if (block::has_flag(files_[fd]->flags, block::FileFlags::Sync)) fsync(path, 0, fi);
    else if (block::has_flag(files_[fd]->flags, block::FileFlags::Dsync)) fsync(path, 1, fi);

    return int(written);
}

int FsState::truncate(std::string_view path, off_t newsize, fuse_file_info* fi) {
    auto coord_res = resolve_path(path);
    if (!coord_res) return coord_res.error();
    block::Coord coord = *coord_res;

    block::Header h{};
    if (fi) {
        block::read_file(vk_, *files_[fi->fh], as_bytes_mut(h), 0);
    } else {
        h = block::read_header(vk_, *staging_, coord);
    }

    // walk chain via headers and track the tail fd alongside if open
    uint32_t blocks = 0;
    block::Coord curr_c = coord;
    block::Header curr_h = h;
    int curr_fd = fi ? int(fi->fh) : -1;
    while (auto nc = block::child_coord(curr_c, curr_h.next_lfs_block)) {
        curr_c = *nc;
        curr_h = block::read_header(vk_, *staging_, curr_c);
        if (curr_fd != -1) curr_fd = files_[curr_fd]->lfs_fd;
        ++blocks;
    }

    uint32_t lastblock = block::num_blocks(size_t(newsize)) - 1;
    while (blocks < lastblock) {
        if (place_lfs_block(curr_c, curr_fd) < 0) return -ENOSPC;
        if (curr_fd != -1) curr_fd = files_[curr_fd]->lfs_fd;
        curr_h = block::read_header(vk_, *staging_, curr_c);
        ++blocks;
    }

    // ascending the chain by inverting child_coord. unbind frees the tile,
    // and for open files we also drop the Block and clear the parent's lfs_fd
    // so fsync won't write to a freed tile.
    bool shrunk = blocks > lastblock;
    while (blocks > lastblock) {
        block::unbind_and_free(vk_, curr_c, curr_h.memory_handle);
        curr_c.mip++;
        curr_c.block_x /= 2;
        curr_c.block_y /= 2;
        if (curr_fd != -1) {
            // drop the freed block from the chain and rewind to its parent
            int parent = int(fi->fh);
            while (files_[parent]->lfs_fd != curr_fd) parent = files_[parent]->lfs_fd;
            files_[curr_fd].reset();
            curr_fd = parent;
            files_[curr_fd]->lfs_fd = -1;
            block::read_file(vk_, *files_[curr_fd], as_bytes_mut(curr_h), 0);
        } else {
            curr_h = block::read_header(vk_, *staging_, curr_c);
        }
        --blocks;
    }
    if (shrunk) {
        curr_h.next_lfs_block = block::kLfsLeaf;
        if (curr_fd != -1) {
            block::write_file(vk_, *files_[curr_fd], as_bytes_ro(curr_h), 0);
            block::write_coord(vk_, curr_c, *files_[curr_fd]);
        } else {
            block::write_header(vk_, *staging_, curr_c, curr_h);
        }
    }

    if (fi) {
        auto& tile = *files_[fi->fh];
        block::Header fh{};
        block::read_file(vk_, tile, as_bytes_mut(fh), 0);
        fh.size = size_t(newsize);
        block::write_file(vk_, tile, as_bytes_ro(fh), 0);
        if (block::has_flag(tile.flags, block::FileFlags::Sync)) {
            block::write_coord(vk_, coord, tile);
        }
    } else {
        h.size = size_t(newsize);
        block::write_header(vk_, *staging_, coord, h);
    }
    return 0;
}

int FsState::release(fuse_file_info* fi) {
    int fd = int(fi->fh);
    while (fd != -1) {
        int next = files_[fd]->lfs_fd;
        files_[fd].reset();
        fd = next;
    }
    return 0;
}

int FsState::opendir(std::string_view path, fuse_file_info* fi) {
    int fd = next_open_fd();
    if (fd < 0) return -ENFILE;

    files_[fd].emplace(block::create_block(vk_));
    fi->fh = uint64_t(fd);

    auto coord = block::path_coord(path);
    block::read_coord(vk_, coord, *files_[fd]);
    return 0;
}

int FsState::readdir(void* buf, fuse_fill_dir_t filler, fuse_file_info* fi) {
    int fd = int(fi->fh);
    DirData data;
    block::read_file(vk_, *files_[fd], std::span<std::byte>{data}, sizeof(block::Header));

    int err = 0;
    dir::for_each_dirent(data, [&](dir::Dirent e) {
        if (e.name.empty()) return false;
        // name lives in data and is bounded by the trailing null we wrote
        if (filler(buf, e.name.data(), nullptr, 0, fuse_fill_dir_flags{}) != 0) {
            err = -ENOMEM;
            return false;
        }
        return true;
    });
    return err;
}

int FsState::releasedir(fuse_file_info* fi) {
    files_[fi->fh].reset();
    return 0;
}

} // namespace vkfs
