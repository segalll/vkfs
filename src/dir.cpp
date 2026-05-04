#include "dir.hpp"

namespace vkfs::dir {

std::optional<Dirent> find_dirent(std::span<const std::byte> buf, std::string_view name) {
    std::optional<Dirent> result;
    for_each_dirent(buf, [&](Dirent e) {
        if (e.name.empty()) return false;
        if (e.name == name) {
            result = e;
            return false;
        }
        return true;
    });
    return result;
}

bool place_dirent(std::span<std::byte> buf, std::string_view name, uint16_t ino) {
    size_t pos = 0;
    for_each_dirent(buf, [&](Dirent e) {
        if (e.name.empty()) return false;
        pos = e.offset + sizeof(uint16_t) + e.name.size() + 1;
        return true;
    });
    if (pos + sizeof(uint16_t) + name.size() + 1 > buf.size()) return false;
    std::memcpy(buf.data() + pos, &ino, sizeof(ino));
    std::memcpy(buf.data() + pos + sizeof(uint16_t), name.data(), name.size());
    buf[pos + sizeof(uint16_t) + name.size()] = std::byte{0};
    return true;
}

void remove_dirent(std::span<std::byte> buf, const Dirent& e) {
    size_t entry_size = sizeof(uint16_t) + e.name.size() + 1;
    size_t after = e.offset + entry_size;
    if (after < buf.size()) {
        size_t tail = buf.size() - after;
        std::memmove(buf.data() + e.offset, buf.data() + after, tail);
        std::memset(buf.data() + e.offset + tail, 0, entry_size);
    } else {
        std::memset(buf.data() + e.offset, 0, entry_size);
    }
}

} // namespace vkfs::dir
