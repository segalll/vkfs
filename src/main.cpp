#include "fs.hpp"
#include "fuse_ops.hpp"

#include <cstdio>
#include <exception>
#include <memory>

int main(int argc, char** argv) {
    if (argc < 2 || argv[argc - 1][0] == '-') {
        std::fprintf(stderr, "usage: vkfs [FUSE and mount options] mountpoint\n");
        return 1;
    }
    try {
        auto state = std::make_unique<vkfs::FsState>();
        return fuse_main(argc, argv, &vkfs::operations, state.get());
    } catch (const std::exception& e) {
        std::fprintf(stderr, "vkfs: %s\n", e.what());
        return 1;
    }
}
