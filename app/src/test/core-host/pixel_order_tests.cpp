// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// Reality Fighters paints a face into a swizzled surface and copies its memory into a texture. Such surfaces were never written to memory,
// and the face stayed black. The bytes written must lie where a texture of the same kind reads them.

#include <gtest/gtest.h>
#include <renderer/functions.h>
#include <renderer/pixel_order.h>

#include <cstdint>
#include <cstring>
#include <vector>

using renderer::PixelOrder;

namespace {
std::vector<uint8_t> picture(const uint32_t width, const uint32_t height, const uint32_t bytes) {
    std::vector<uint8_t> rows(static_cast<size_t>(width) * height * bytes);
    uint32_t v = 0x1234567;
    for (uint8_t &byte : rows)
        byte = static_cast<uint8_t>((v = v * 1664525 + 1013904223) >> 24);
    return rows;
}

// chunk by chunk, as the memory is made when somebody reads it
std::vector<uint8_t> memory_of(const std::vector<uint8_t> &rows, const bool swizzled, const uint32_t width, const uint32_t height, const uint32_t bytes) {
    const PixelOrder order(swizzled, width, height);
    std::vector<uint8_t> memory(rows.size());
    EXPECT_EQ(static_cast<size_t>(order.chunks()) * order.chunk_pixels() * bytes, memory.size());
    for (uint32_t chunk = order.chunks(); chunk-- > 0;) {
        const auto [x, y] = order.corner(chunk);
        for (uint32_t row = 0; row < order.side(); ++row)
            order.place_row(memory.data() + static_cast<size_t>(chunk) * order.chunk_pixels() * bytes, row, rows.data() + (static_cast<size_t>(y + row) * width + x) * bytes, bytes);
    }
    return memory;
}
} // namespace

TEST(PixelOrder, ASwizzledSurfaceIsReadBackByATexture) {
    for (const uint32_t bytes : { 1u, 2u, 4u, 8u })
        for (const auto [width, height] : { std::pair{ 512u, 512u }, { 128u, 128u }, { 256u, 64u }, { 64u, 1024u }, { 128u, 16u }, { 8u, 64u }, { 4u, 4u }, { 1u, 1u }, { 1u, 8u } }) {
            const std::vector<uint8_t> rows = picture(width, height, bytes), memory = memory_of(rows, true, width, height, bytes);
            std::vector<uint8_t> read(rows.size());
            renderer::texture::swizzled_texture_to_linear_texture(read.data(), memory.data(), width, height, bytes * 8);
            EXPECT_EQ(read, rows) << width << 'x' << height << " of " << bytes;
        }
}

TEST(PixelOrder, ATiledSurfaceIsReadBackByATexture) {
    for (const uint32_t bytes : { 1u, 2u, 4u, 8u })
        for (const auto [width, height] : { std::pair{ 960u, 544u }, { 32u, 32u }, { 64u, 96u } }) {
            const std::vector<uint8_t> rows = picture(width, height, bytes), memory = memory_of(rows, false, width, height, bytes);
            std::vector<uint8_t> read(rows.size());
            renderer::texture::tiled_texture_to_linear_texture(read.data(), memory.data(), width, height, bytes * 8);
            EXPECT_EQ(read, rows) << width << 'x' << height << " of " << bytes;
        }
}

TEST(PixelOrder, OnlyWhereEveryByteIsKnown) {
    EXPECT_TRUE(PixelOrder::known(true, 512, 256, 512));
    EXPECT_FALSE(PixelOrder::known(true, 480, 256, 480)) << "no Z-curve";
    EXPECT_FALSE(PixelOrder::known(true, 256, 256, 512)) << "memory beside the picture";
    EXPECT_TRUE(PixelOrder::known(false, 960, 544, 960));
    EXPECT_FALSE(PixelOrder::known(false, 960, 540, 960)) << "half a row of tiles";
    EXPECT_FALSE(PixelOrder::known(false, 0, 544, 0));
}
