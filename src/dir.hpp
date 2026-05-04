#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

namespace vkfs::dir {

// directory data is a sequence of uint16_t inode followed by null-terminated
// name. the first record with an empty name marks the end of the live entries.
struct Dirent {
    size_t offset;
    uint16_t ino;
    std::string_view name;
};

// callback returns true to continue, false to stop. callbacks should return
// false on the first empty-name record to stop at the end of live entries.
// callers walking past it would just read trailing zeros.
template <typename Fn>
void for_each_dirent(std::span<const std::byte> buf, Fn&& fn) {
    size_t pos = 0;
    while (pos + sizeof(uint16_t) < buf.size()) {
        uint16_t ino;
        std::memcpy(&ino, buf.data() + pos, sizeof(ino));
        const char* c = reinterpret_cast<const char*>(buf.data() + pos + sizeof(uint16_t));
        size_t avail = buf.size() - (pos + sizeof(uint16_t));
        std::string_view name{c, ::strnlen(c, avail)};
        if (!fn(Dirent{pos, ino, name})) return;
        pos += sizeof(uint16_t) + name.size() + 1;
    }
}

std::optional<Dirent> find_dirent(std::span<const std::byte> buf, std::string_view name);
bool place_dirent(std::span<std::byte> buf, std::string_view name, uint16_t ino);
void remove_dirent(std::span<std::byte> buf, const Dirent& e);

} // namespace vkfs::dir
