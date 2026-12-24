// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include <gxm/program_sources.h>
#include <threads/queue.h>

#include <vector>

TEST(ProgramSources, OneCopyForTheSameBytesAtTheSameAddress) {
    gxm::ProgramSources sources(1000);
    std::vector<uint8_t> bytes(100, 1);
    const auto first = sources.get(0x1000, bytes.data(), 100);
    ASSERT_TRUE(first);
    EXPECT_EQ(first, sources.get(0x1000, bytes.data(), 100));
    EXPECT_NE(first, sources.get(0x2000, bytes.data(), 100));

    // the game loaded another program there, the old one is still in use
    bytes[50] = 2;
    const auto second = sources.get(0x1000, bytes.data(), 100);
    ASSERT_TRUE(second);
    EXPECT_NE(first, second);
    EXPECT_EQ((*first)[50], 1);
    EXPECT_EQ((*second)[50], 2);
    EXPECT_EQ(sources.get(0x1000, bytes.data(), 60)->size(), 60u);
}

TEST(ProgramSources, TheLimitCountsWhatIsInUse) {
    const std::vector<uint8_t> bytes(600);
    gxm::ProgramSources::Source kept;
    {
        gxm::ProgramSources sources(1000);
        auto first = sources.get(0x1000, bytes.data(), 600);
        ASSERT_TRUE(first);
        EXPECT_FALSE(sources.get(0x2000, bytes.data(), 600));
        EXPECT_EQ(first, sources.get(0x1000, bytes.data(), 600));
        first.reset();
        kept = sources.get(0x2000, bytes.data(), 600);
        ASSERT_TRUE(kept);
        // thousands of programs come and go
        kept.reset();
        for (uint32_t i = 0; i < 5000; i++)
            ASSERT_TRUE(sources.get(0x4000 + i * 16, bytes.data(), 600));
        kept = sources.get(0x2000, bytes.data(), 600);
    }
    // outlives the owner
    EXPECT_EQ(kept->size(), 600u);
}

TEST(QueuePushed, CountsOnlyWhatWentIn) {
    Queue<int> queue;
    queue.maxPendingCount_ = 2;
    queue.push(1);
    EXPECT_TRUE(queue.try_push(2));
    EXPECT_FALSE(queue.try_push(3));
    EXPECT_EQ(queue.pushed(), 2u);
    queue.pop();
    EXPECT_EQ(queue.pushed(), 2u);
    queue.abort();
    queue.push(4);
    EXPECT_EQ(queue.pushed(), 2u);
}
