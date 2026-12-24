// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include <gtest/gtest.h>

#include <renderer/transfer_copy.h>

#include <array>
#include <random>

using namespace renderer::transfer;

namespace {

// The swizzled place of a pixel, bit by bit
uint32_t morton(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    uint32_t result = 0, shift = 0;
    for (uint32_t bit = 0; bit < 16; bit++) {
        const bool in_width = (1u << bit) < width, in_height = (1u << bit) < height;
        if (in_width && in_height) {
            result |= ((y >> bit) & 1) << shift++;
            result |= ((x >> bit) & 1) << shift++;
        } else if (in_width) {
            result |= ((x >> bit) & 1) << shift++;
        } else if (in_height) {
            result |= ((y >> bit) & 1) << shift++;
        }
    }
    return result;
}

int64_t place(const CopyImage &image, uint32_t x, uint32_t y, uint32_t bytes) {
    if (image.layout == Layout::linear)
        return y * image.stride + static_cast<int64_t>(x) * bytes;
    if (image.layout == Layout::tiled)
        return ((image.stride / bytes / 32 * (y / 32) + x / 32) * 1024 + (y % 32) * 32 + x % 32) * bytes;
    return static_cast<int64_t>(morton(x, y, image.width, image.height)) * bytes;
}

// Pixel by pixel, from a source that nothing writes to
void copy_reference(const std::vector<uint8_t> &memory_before, uint8_t *memory, const CopyImage &src, const CopyImage &dst, uint32_t width, uint32_t height, uint32_t bytes,
    ColorKey key, uint32_t key_value, uint32_t key_mask) {
    const bool keyed = key != ColorKey::none && bytes != 3 && bytes != 16;
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            const uint8_t *const from = memory_before.data() + (src.base - memory) + place(src, src.x + x, src.y + y, bytes);
            uint64_t value = 0;
            std::memcpy(&value, from, std::min(bytes, 8u));
            if (keyed && ((value & key_mask) == key_value) != (key == ColorKey::pass))
                continue;
            std::memcpy(dst.base + place(dst, dst.x + x, dst.y + y, bytes), from, bytes);
        }
    }
}

} // namespace

TEST(TransferCopy, random_copies_match_the_pixel_by_pixel_reference) {
    std::mt19937 random(20261224);
    const auto below = [&](uint32_t limit) { return static_cast<uint32_t>(random() % limit); };
    constexpr size_t image_bytes = 192 * 192 * 16;
    std::vector<uint8_t> memory(2 * image_bytes);
    // few values, so that colour keys hit
    for (uint8_t &value : memory)
        value = static_cast<uint8_t>(random() & 3);
    uint32_t overlapping = 0;
    for (int round = 0; round < 1000; round++) {
        const uint32_t bytes = std::array{ 1u, 2u, 3u, 4u, 8u, 16u }[below(6)];
        const ColorKey key = static_cast<ColorKey>(below(3));
        const auto image = [&](uint32_t width, uint32_t height, size_t base) {
            const Layout layout = static_cast<Layout>(below(3));
            CopyImage result{ memory.data() + base, layout, 0, 0, 0, width, height };
            if (layout == Layout::swizzled)
                return result; // the copied area is the whole image
            result.x = below(40);
            result.y = below(40);
            const uint32_t least = result.x + width;
            result.stride = layout == Layout::tiled ? (least + 31) / 32 * 32 * bytes : (least + (below(2) ? below(20) : 0)) * bytes;
            if (layout == Layout::linear && below(4) == 0)
                result.x = 0, result.stride = width * bytes;
            return result;
        };
        const bool power = below(2) == 0;
        const uint32_t width = power ? 1u << below(8) : 1 + below(128), height = power ? 1u << below(8) : 1 + below(128);
        const bool same_memory = below(4) == 0;
        CopyImage src = image(width, height, 0), dst = image(width, height, same_memory ? below(64) * bytes : image_bytes);
        if (!power) {
            // swizzled images have sides of powers of two
            if (src.layout == Layout::swizzled)
                src.layout = Layout::linear, src.stride = width * bytes;
            if (dst.layout == Layout::swizzled)
                dst.layout = Layout::linear, dst.stride = width * bytes;
        }
        overlapping += same_memory;
        const uint32_t key_mask = below(2) ? 0xFFFFFFFF : 0x3;
        const uint32_t key_value = below(4);

        const std::vector<uint8_t> before = memory;
        std::vector<uint8_t> expected = memory;
        CopyImage expected_src = src, expected_dst = dst;
        expected_src.base = expected.data() + (src.base - memory.data());
        expected_dst.base = expected.data() + (dst.base - memory.data());
        copy_reference(before, expected.data(), expected_src, expected_dst, width, height, bytes, key, key_value, key_mask);
        copy_pixels(src, dst, width, height, bytes, key, key_value, key_mask);
        ASSERT_TRUE(memory == expected) << "round " << round << ": " << width << "x" << height << " of " << bytes << " bytes, layouts " << static_cast<int>(src.layout) << " to " << static_cast<int>(dst.layout) << ", key " << static_cast<int>(key);
    }
    EXPECT_GT(overlapping, 150u);
}

TEST(TransferCopy, nothing_to_copy) {
    uint8_t pixel = 7, other = 9;
    copy_pixels({ &pixel, Layout::linear, 1, 0, 0, 0, 0 }, { &other, Layout::linear, 1, 0, 0, 0, 0 }, 0, 5, 1);
    EXPECT_EQ(other, 9);
}
