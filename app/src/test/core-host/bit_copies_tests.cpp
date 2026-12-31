// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// Bytes moved between pictures of different formats: on Adreno through a buffer, because the driver needs up to 28 ms of the CPU for a direct
// copy (MLB 14 ran at 15 fps instead of 60). The regions must lie apart in the buffer and stay where they were in the pictures.
#include <renderer/vulkan/bit_copies.h>

#include <gtest/gtest.h>

using renderer::vulkan::bit_copies;
using renderer::vulkan::copy_bits_by_buffer;

namespace {
vk::ImageCopy region(int32_t sx, int32_t sy, uint32_t level, int32_t dx, int32_t dy, uint32_t w, uint32_t h) {
    return { .srcSubresource = { vk::ImageAspectFlagBits::eColor, 0, 0, 1 }, .srcOffset = { sx, sy, 0 }, .dstSubresource = { vk::ImageAspectFlagBits::eColor, level, 0, 1 }, .dstOffset = { dx, dy, 0 }, .extent = { w, h, 1 } };
}
} // namespace

TEST(BitCopies, OnlyWhereTheDriverMakesAPictureForThem) {
    const vk::Format floats = vk::Format::eR16G16B16A16Sfloat, integers = vk::Format::eR16G16B16A16Unorm;
    EXPECT_TRUE(copy_bits_by_buffer(true, floats, integers));
    EXPECT_FALSE(copy_bits_by_buffer(true, floats, floats));
    EXPECT_FALSE(copy_bits_by_buffer(false, floats, integers)) << "Mali copies at once";
}

TEST(BitCopies, EveryPointArrivesWhereADirectCopyPutsIt) {
    for (const uint32_t point : { 1u, 2u, 4u, 8u, 16u }) {
        // the levels of the crowd of MLB 14, and one that is smaller than the alignment
        const std::vector<vk::ImageCopy> copies{ region(0, 0, 0, 0, 0, 256, 256), region(0, 256, 1, 0, 0, 128, 128), region(64, 320, 2, 3, 5, 7, 3), region(9, 1, 3, 0, 0, 1, 1), region(2, 2, 4, 1, 1, 1, 1) };
        const renderer::vulkan::BitCopies made = bit_copies(copies, point);
        ASSERT_EQ(made.into_buffer.size(), copies.size());
        ASSERT_EQ(made.out_of_buffer.size(), copies.size());
        vk::DeviceSize end = 0;
        for (size_t i = 0; i < copies.size(); i++) {
            const vk::BufferImageCopy &in = made.into_buffer[i], &out = made.out_of_buffer[i];
            EXPECT_EQ(in.bufferOffset, out.bufferOffset);
            EXPECT_EQ(in.bufferOffset % std::max(point, 4u), 0u);
            EXPECT_GE(in.bufferOffset, end) << "over the region before it";
            end = in.bufferOffset + static_cast<vk::DeviceSize>(copies[i].extent.width) * copies[i].extent.height * point;
            EXPECT_EQ(in.bufferRowLength, 0u);
            EXPECT_EQ(out.bufferRowLength, 0u);
            EXPECT_EQ(in.imageSubresource, copies[i].srcSubresource);
            EXPECT_EQ(in.imageOffset, copies[i].srcOffset);
            EXPECT_EQ(in.imageExtent, copies[i].extent);
            EXPECT_EQ(out.imageSubresource, copies[i].dstSubresource);
            EXPECT_EQ(out.imageOffset, copies[i].dstOffset);
            EXPECT_EQ(out.imageExtent, copies[i].extent);
        }
        EXPECT_LE(end, made.size);
    }
}
