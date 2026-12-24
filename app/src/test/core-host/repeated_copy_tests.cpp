// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/repeated_copy.h>

#include <gtest/gtest.h>

using renderer::RepeatedCopies;

namespace {
struct RepeatedCopy : testing::Test {
    static constexpr Address from = 0x60600000, to = 0x61400000;
    static constexpr uint32_t size = 704 * 576 * 4;
    RepeatedCopies copies;
    std::vector<std::shared_ptr<std::atomic<bool>>> watched;
    int made = 0;
    bool equal = true;

    void frame(Address source = from) {
        if (copies.is_done(source, to, size))
            return;
        made++;
        copies.made(source, to, size, [&](Address, uint32_t, const std::shared_ptr<std::atomic<bool>> &changed) { watched.push_back(changed); }, [&] { return equal; });
    }
    void write() {
        for (const auto &changed : watched)
            changed->store(true);
        watched.clear();
    }
};
} // namespace

TEST_F(RepeatedCopy, IsMadeTwiceAndThenNotAgain) {
    for (int i = 0; i < 100; i++)
        frame();
    EXPECT_EQ(made, 2);
    EXPECT_EQ(watched.size(), 2u); // both sides
}

TEST_F(RepeatedCopy, AWriteOnEitherSideBringsItBack) {
    for (int i = 0; i < 10; i++)
        frame();
    write();
    frame();
    EXPECT_EQ(made, 3);
    frame();
    EXPECT_EQ(made, 3);
}

TEST_F(RepeatedCopy, AWriteBeforeTheWatchStartedIsSeen) {
    equal = false;
    for (int i = 0; i < 3; i++)
        frame();
    EXPECT_EQ(made, 3);
    equal = true;
    for (int i = 0; i < 300; i++)
        frame();
    EXPECT_LT(made, 200); // it is tried again some time
}

TEST_F(RepeatedCopy, OneThatChangesEveryTimeIsHardlyWatched) {
    size_t watches = 0;
    for (int i = 0; i < 1200; i++) {
        frame();
        watches += watched.size();
        write();
    }
    EXPECT_EQ(made, 1200);
    EXPECT_LE(watches, 30u);
}

TEST_F(RepeatedCopy, OnlyTheVerySameCopyCounts) {
    frame();
    frame();
    EXPECT_TRUE(copies.is_done(from, to, size));
    EXPECT_FALSE(copies.is_done(from + 4, to, size));
    EXPECT_FALSE(copies.is_done(from, to, size - 4));
    EXPECT_FALSE(copies.is_done(from, to + 4, size));
}

TEST_F(RepeatedCopy, SmallAndOverlappingOnesAreLeftAlone) {
    for (int i = 0; i < 4; i++) {
        copies.made(from, to, 4096, [&](Address, uint32_t, const auto &) { FAIL(); }, [] { return true; });
        copies.made(from, from + 4096, size, [&](Address, uint32_t, const auto &) { FAIL(); }, [] { return true; });
    }
    EXPECT_FALSE(copies.is_done(from, to, 4096));
}
