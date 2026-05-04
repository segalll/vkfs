# vkfs

A FUSE filesystem whose entire contents live inside a sparse Vulkan image.

## How it works

The filesystem is one 16384×16384 sparse Vulkan image (`R8_UINT`, 15 mip levels), divided into 256×256-byte tiles. Each file is placed by hashing its path:

```
sha256(path) -> (mip in {1, 2, 5, 6}, block_x, block_y)
```

The first 96 bytes of every occupied tile hold a `Header` (size, mode, uid/gid, timestamps, link count, chain pointer). The remaining 65440 bytes are the file payload.

Files larger than one tile chain into child tiles at smaller mip levels. Each tile has up to four child slots and the chain is linear, so the maximum chain depth is bounded by the hashed mip. In practice this means per-path file size ceilings of roughly 65 KB up to 458 KB, depending on which mip the path hashes to.

Directories use the same layout. The data area is a sequence of `(uint16_t inode, null-terminated name)` records, kept compacted on insert and remove.

Storage is not persistent, the sparse image lives in Vulkan device memory and is recreated on every mount.

## Requirements

- CMake >= 3.25, a C++23 compiler (GCC >= 14 or recent Clang)
- libfuse3
- Vulkan loader and a CPU driver (e.g. lavapipe). The device picker filters for `VK_PHYSICAL_DEVICE_TYPE_CPU` with sparse-residency support.
- libcrypto (for SHA-256)
- vulkan-hpp (ships with the Vulkan SDK)

## Build

```sh
cmake -S . -B build
cmake --build build
```

## Run

```sh
mkdir /tmp/mnt
./build/vkfs /tmp/mnt
```

For development, foreground and single-threaded with FUSE attribute caching disabled (the cache can mask the effects of recent ops on a non-persistent FS):

```sh
./build/vkfs -f -s -o attr_timeout=0,entry_timeout=0 /tmp/mnt
```

To unmount:

```sh
fusermount3 -u /tmp/mnt
```
