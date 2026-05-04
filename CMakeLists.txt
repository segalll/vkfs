cmake_minimum_required(VERSION 3.25)
project(vkfs LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Vulkan REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FUSE3  REQUIRED IMPORTED_TARGET fuse3)
pkg_check_modules(CRYPTO REQUIRED IMPORTED_TARGET libcrypto)

add_executable(vkfs
    src/main.cpp
    src/fuse_ops.cpp
    src/fs.cpp
    src/coord.cpp
    src/block.cpp
    src/dir.cpp
    src/vulkan_ctx.cpp
)

target_compile_options(vkfs PRIVATE -Wall -Wextra -Wpedantic -Wno-missing-field-initializers)
target_compile_definitions(vkfs PRIVATE
    FUSE_USE_VERSION=314
    VULKAN_HPP_NO_CONSTRUCTORS
)
target_link_libraries(vkfs PRIVATE Vulkan::Vulkan PkgConfig::FUSE3 PkgConfig::CRYPTO)
