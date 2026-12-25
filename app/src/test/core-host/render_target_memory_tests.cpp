// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include <gxm/render_target_memory.h>

// What a real console answered (lab program twin27)
TEST(RenderTargetMemory, is_that_of_the_console) {
    struct Case {
        uint32_t width, height, samples;
        uint32_t of_scenes[8];
    };
    constexpr Case cases[] = {
        { 64, 64, 0, { 0x15000, 0x1f000, 0x2b000, 0x36000, 0x43000, 0x4e000, 0x59000, 0x64000 } },
        { 64, 64, 1, { 0x23000, 0x33000, 0x45000, 0x56000, 0x69000, 0x7a000, 0x8b000, 0x9c000 } },
        { 480, 272, 2, { 0x2d000, 0x47000, 0x63000, 0x7e000, 0x9b000, 0xb6000, 0xd1000, 0xec000 } },
        { 960, 544, 0, { 0x2d000, 0x47000, 0x63000, 0x7e000, 0x9b000, 0xb6000, 0xd1000, 0xec000 } },
        { 960, 544, 1, { 0x5d000, 0x8f000, 0xc3000, 0xf6000, 0x12b000, 0x15e000, 0x191000, 0x1c4000 } },
        { 960, 544, 2, { 0x8d000, 0xef000, 0x153000, 0x1b6000, 0x21b000, 0x27e000, 0x2e1000, 0x344000 } },
        { 1024, 1024, 0, { 0x33000, 0x53000, 0x75000, 0x96000, 0xb9000, 0xda000, 0xfb000, 0x11c000 } },
        { 2048, 512, 2, { 0xf3000, 0x15b000, 0x1c5000, 0x22e000, 0x299000, 0x302000, 0x36b000, 0x3d4000 } },
        { 4096, 4096, 0, { 0x213000, 0x39b000, 0x525000, 0x6ae000, 0x839000, 0x9c2000, 0xb4b000, 0xcd4000 } },
        { 4096, 4096, 2, { 0x813000, 0xe1b000, 0x1425000, 0x1a2e000, 0x2039000, 0x2642000, 0x2c4b000, 0x3254000 } },
    };
    for (const Case &c : cases) {
        for (uint32_t scenes = 1; scenes <= 8; ++scenes)
            EXPECT_EQ(gxm::render_target_memory(c.width, c.height, scenes, c.samples), c.of_scenes[scenes - 1])
                << c.width << 'x' << c.height << " samples " << c.samples << " scenes " << scenes;
    }
}

TEST(RenderTargetMemory, sides_in_blocks_of_512_pixels) {
    constexpr uint32_t wide[] = { 0x15000, 0x23000, 0x43000, 0x45000, 0xad000, 0xb3000, 0xbb000, 0xbd000 };
    for (uint32_t blocks = 1; blocks <= 8; ++blocks) {
        for (const uint32_t pixels : { blocks * 512 - 511, blocks * 512 }) {
            EXPECT_EQ(gxm::render_target_memory(pixels, 32, 1, 0), wide[blocks - 1]) << pixels;
            EXPECT_EQ(gxm::render_target_memory(32, pixels, 1, 0), wide[blocks - 1]) << pixels;
        }
    }
}
