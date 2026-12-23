// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gxm/state.h>

#include <gtest/gtest.h>

TEST(UnreadFrames, EveryFrameIsWaitedForUntilItIsRead) {
    UnreadFrames frames;
    EXPECT_TRUE(frames.none());
    frames.add();
    EXPECT_FALSE(frames.none());
    frames.add();
    frames.done();
    EXPECT_FALSE(frames.none());
    frames.done();
    EXPECT_TRUE(frames.none());
}

TEST(UnreadFrames, FramesOfBeforeAClearNeverCountAgainstNewOnes) {
    UnreadFrames frames;
    frames.add();
    frames.add();
    // the commands were dropped: nobody may wait for them
    frames.clear();
    EXPECT_TRUE(frames.none());
    // or they still arrive: nothing is owed then either
    frames.done();
    frames.done();
    EXPECT_TRUE(frames.none());
    frames.add();
    EXPECT_FALSE(frames.none());
    frames.done();
    EXPECT_TRUE(frames.none());
}

TEST(UnreadFrames, ALookAgainReachesTheSubscribersOfTheQueue) {
    Queue<int> queue;
    int looked = 0;
    const auto token = queue.subscribe_changes([&] { ++looked; });
    queue.notify_changes();
    EXPECT_EQ(looked, 1);
    queue.unsubscribe_changes(token);
    queue.notify_changes();
    EXPECT_EQ(looked, 1);
}
