// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/uniform_block.h>

#include <gtest/gtest.h>

#include <vector>

using renderer::uniform_block_bytes;

namespace {
struct Buffer {
    uint32_t place;
    uint32_t address() const { return place; }
};
const std::vector<Buffer> none;
} // namespace

// Ukiyo no Roushi: its characters are computed into a buffer declared with 128 KiB. Cut to 16 bits that was nothing, the vertices
// never reached the draws on a GPU that keeps its own copy of the memory, and garbage covered the picture.
TEST(UniformBlock, ALongBufferKeepsItsLength) {
    constexpr uint32_t address = 0x641E8700;
    EXPECT_EQ(uniform_block_bytes(131072 / 4, address, 0, none), 131072u);
    EXPECT_EQ(uniform_block_bytes(131072 / 4, address, uint64_t{ address } + 0x100000, none), 131072u);
    for (const uint32_t bytes : { 65532u, 65536u, 65540u, 196608u, 1048576u })
        EXPECT_EQ(uniform_block_bytes(bytes / 4, address, 0, none), bytes);
}

TEST(UniformBlock, ALongBufferEndsWithItsMemory) {
    EXPECT_EQ(uniform_block_bytes(131072 / 4, 0x64000000, 0x64004000, none), 0x4000u);
    EXPECT_EQ(uniform_block_bytes(2048, 0xFFFFF000, 0x100000000ull, none), 0x1000u);
    // the region that was found lies before the buffer: nothing is known about its end
    EXPECT_EQ(uniform_block_bytes(131072 / 4, 0x64004000, 0x64000000, none), 131072u);
    EXPECT_EQ(uniform_block_bytes(1024, 0x64000000, 0x64000100, none), 4096u); // short: as declared
}

TEST(UniformBlock, OnlyAGuessedLengthEndsAtTheNextBuffer) {
    const std::vector<Buffer> buffers{ { 0 }, { 0x1000 }, { 0x1800 }, { 0x1400 } };
    EXPECT_EQ(uniform_block_bytes(2048, 0x1000, 0, buffers), 0x400u);
    EXPECT_EQ(uniform_block_bytes(2048, 0x1800, 0, buffers), 8192u);
    EXPECT_EQ(uniform_block_bytes(1024, 0x1000, 0, buffers), 4096u);
    EXPECT_EQ(uniform_block_bytes(32768, 0x1000, 0, buffers), 131072u);
}
