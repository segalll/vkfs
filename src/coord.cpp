#include "coord.hpp"

#include <openssl/sha.h>

#include <cstring>

namespace vkfs::block {

// hash bits 0 and 2 select mip in {1, 2, 5, 6}, then bits 64.. and 128..
// mask block_x and block_y to that mip's tile grid
Coord path_coord(std::string_view path) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(path.data()), path.size(), hash);

    uint64_t parts[3];
    std::memcpy(parts, hash, sizeof(parts));

    Coord c{};
    c.mip = uint8_t((parts[0] & 0x5) + 1);
    uint8_t mask = uint8_t((1u << (6 - c.mip)) - 1);
    c.block_x = uint8_t(parts[1] & mask);
    c.block_y = uint8_t(parts[2] & mask);
    return c;
}

PathParts split_path(std::string_view path) {
    auto slash = path.find_last_of('/');
    if (slash == 0) {
        return { path.substr(0, 1), path.substr(1) };
    }
    return { path.substr(0, slash), path.substr(slash + 1) };
}

} // namespace vkfs::block
