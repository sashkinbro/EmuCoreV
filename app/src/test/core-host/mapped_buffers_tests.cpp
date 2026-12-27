// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// The memory the GPU uses after a load. Michael Jackson gives a range back between a song and the menu; our release of it waits for the next one, the load
// counted it as one table entry too many ("GPU runtime object tables differ") and the game was closed.

#include <emucorev/savestate/mapped_buffers.h>

#include <gtest/gtest.h>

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
