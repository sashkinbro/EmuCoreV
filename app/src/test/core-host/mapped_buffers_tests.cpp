// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// The memory the GPU uses after a load. Michael Jackson gives a range back between a song and the menu; our release of it waits for the next one, the load
// counted it as one table entry too many ("GPU runtime object tables differ") and the game was closed.

#include <emucorev/savestate/mapped_buffers.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <map>

using emucorev::savestate::buffers_of_mappings;

namespace {
struct Mapping {
    uint32_t size;
};
struct Buffer {
    uint32_t address;
    uint32_t size;
};
using Live = std::map<uint32_t, Mapping, std::greater<uint32_t>>;

struct Answer {
    bool fits;
    std::vector<uint32_t> addresses;
    std::string error;
};

Answer ask(const Live &live, const std::vector<Buffer> &saved) {
    std::vector<const Buffer *> wanted;
    Answer answer;
    answer.fits = buffers_of_mappings(live, saved, wanted, answer.error);
    for (const Buffer *buffer : wanted)
        answer.addresses.push_back(buffer->address);
    return answer;
}
struct FakeBuffer {
    void *mapped_data;
    uint64_t size;
};

// The room behind a range once grew while the check of the load still counted with the old 4 KiB: no save loaded any more
TEST(MappedBuffers, TheBufferTheRendererMakesTakesASave) {
    std::vector<uint8_t> memory(1);
    for (const uint32_t size : { 0x1000u, 0x100000u, 0x3700000u }) {
        const FakeBuffer made{ memory.data(), renderer::vulkan::mapped_buffer_bytes(size) };
        EXPECT_TRUE(emucorev::savestate::mirrors_mapping(&made, size));
        const FakeBuffer other{ memory.data(), renderer::vulkan::mapped_buffer_bytes(size + 0x1000) }, unmapped{ nullptr, made.size };
        EXPECT_FALSE(emucorev::savestate::mirrors_mapping(&other, size));
        EXPECT_FALSE(emucorev::savestate::mirrors_mapping(&unmapped, size));
        EXPECT_FALSE(emucorev::savestate::mirrors_mapping<FakeBuffer>(nullptr, size));
        EXPECT_LE(emucorev::savestate::saved_mapping_bytes(size), made.size); // the page behind the range is in the buffer
    }
}

TEST(MappedBuffers, WhatASaveHoldsOfARangeStaysTheSame) { // or the saves of the players do not load
    EXPECT_EQ(emucorev::savestate::saved_mapping_bytes(0x100000), 0x101000u);
    EXPECT_EQ(emucorev::savestate::saved_mapping_bytes(0xFFFFF000u), 0x100000000ull);
}

TEST(MappedBuffers, NothingOldIsLeftBehindTheRange) {
    constexpr uint32_t size = 0x2000;
    std::vector<uint8_t> memory(size, 0x5A), gpu(renderer::vulkan::mapped_buffer_bytes(size) + 16, 0xEE);
    emucorev::savestate::mirror_of_memory(gpu.data(), memory.data(), size);
    EXPECT_TRUE(std::all_of(gpu.begin(), gpu.begin() + size, [](uint8_t b) { return b == 0x5A; }));
    EXPECT_TRUE(std::all_of(gpu.begin() + size, gpu.end() - 16, [](uint8_t b) { return b == 0; }));
    EXPECT_TRUE(std::all_of(gpu.end() - 16, gpu.end(), [](uint8_t b) { return b == 0xEE; }));
}

} // namespace

TEST(MappedBuffers, EveryRangeGetsItsContents) {
    const Answer answer = ask({ { 0x1000, { 0x1000 } }, { 0x4000, { 0x2000 } } }, { { 0x1000, 0x1000 }, { 0x4000, 0x2000 } });
    EXPECT_TRUE(answer.fits) << answer.error;
    EXPECT_EQ(answer.addresses, (std::vector<uint32_t>{ 0x1000, 0x4000 }));
}

TEST(MappedBuffers, ARangeThatWasGivenBackIsLeftOut) {
    const Answer answer = ask({ { 0x4000, { 0x2000 } } }, { { 0x1000, 0x1000 }, { 0x4000, 0x2000 } });
    EXPECT_TRUE(answer.fits) << answer.error;
    EXPECT_EQ(answer.addresses, (std::vector<uint32_t>{ 0x4000 }));
}

TEST(MappedBuffers, ARangeWithoutContentsIsRefused) {
    const Answer answer = ask({ { 0x1000, { 0x1000 } }, { 0x4000, { 0x2000 } } }, { { 0x4000, 0x2000 } });
    EXPECT_FALSE(answer.fits);
    EXPECT_FALSE(answer.error.empty());
}

TEST(MappedBuffers, AnotherSizeIsRefused) {
    const Answer answer = ask({ { 0x1000, { 0x1000 } } }, { { 0x1000, 0x2000 } });
    EXPECT_FALSE(answer.fits);
    EXPECT_FALSE(answer.error.empty());
}
