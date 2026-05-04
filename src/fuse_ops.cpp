#include "fuse_ops.hpp"
#include "fs.hpp"

namespace {

vkfs::FsState& state() { return vkfs::FsState::current(); }

void* op_init(fuse_conn_info*, fuse_config*) {
    auto& s = state();
    s.init();
    return &s;
}

int op_getattr(const char* path, struct stat* sb, fuse_file_info* fi) {
    return state().getattr(path, sb, fi);
}
int op_mknod(const char* path, mode_t mode, dev_t dev) {
    return state().mknod(path, mode, dev);
}
int op_mkdir(const char* path, mode_t mode) {
    return state().mkdir(path, mode);
}
int op_rmdir(const char* path) {
    return state().rmdir(path);
}
int op_link(const char* path, const char* newpath) {
    return state().link(path, newpath);
}
int op_unlink(const char* path) {
    return state().unlink(path);
}
int op_rename(const char* path, const char* newpath, unsigned int flags) {
    return state().rename(path, newpath, flags);
}
int op_chmod(const char* path, mode_t mode, fuse_file_info* fi) {
    return state().chmod(path, mode, fi);
}
int op_chown(const char* path, uid_t uid, gid_t gid, fuse_file_info* fi) {
    return state().chown(path, uid, gid, fi);
}
int op_utimens(const char* path, const timespec tv[2], fuse_file_info* fi) {
    return state().utimens(path, tv, fi);
}
int op_truncate(const char* path, off_t size, fuse_file_info* fi) {
    return state().truncate(path, size, fi);
}
int op_open(const char* path, fuse_file_info* fi) {
    return state().open(path, fi);
}
int op_read(const char*, char* buf, size_t size, off_t offset, fuse_file_info* fi) {
    return state().read(buf, size, offset, fi);
}
int op_write(const char* path, const char* buf, size_t size, off_t offset, fuse_file_info* fi) {
    return state().write(path, buf, size, offset, fi);
}
int op_release(const char*, fuse_file_info* fi) {
    return state().release(fi);
}
int op_fsync(const char* path, int datasync, fuse_file_info* fi) {
    return state().fsync(path, datasync, fi);
}
int op_flush(const char* path, fuse_file_info* fi) {
    return state().flush(path, fi);
}
int op_opendir(const char* path, fuse_file_info* fi) {
    return state().opendir(path, fi);
}
int op_readdir(const char*, void* buf, fuse_fill_dir_t filler,
               off_t, fuse_file_info* fi, fuse_readdir_flags) {
    return state().readdir(buf, filler, fi);
}
int op_releasedir(const char*, fuse_file_info* fi) {
    return state().releasedir(fi);
}
int op_fsyncdir(const char*, int, fuse_file_info*) { return 0; }

} // namespace

namespace vkfs {

const fuse_operations operations = {
    .getattr = op_getattr,
    .mknod = op_mknod,
    .mkdir = op_mkdir,
    .unlink = op_unlink,
    .rmdir = op_rmdir,
    .rename = op_rename,
    .link = op_link,
    .chmod = op_chmod,
    .chown = op_chown,
    .truncate = op_truncate,
    .open = op_open,
    .read = op_read,
    .write = op_write,
    .flush = op_flush,
    .release = op_release,
    .fsync = op_fsync,
    .opendir = op_opendir,
    .readdir = op_readdir,
    .releasedir = op_releasedir,
    .fsyncdir = op_fsyncdir,
    .init = op_init,
    .utimens = op_utimens,
};

} // namespace vkfs
