// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// Host tests for the frame rate a game asks for with its vblank waits, and the ADPF target made of it.
#include <display/flip_pace.h>
#include <renderer/android_adpf.h>

#include <gtest/gtest.h>

using renderer::adpf::TargetFrameNs;

namespace {
void frames(FlipPace &pace, int count, int vcount) {
    for (int i = 0; i < count; i++) {
        pace.waits(vcount);
        pace.flipped();
    }
}
} // namespace

TEST(FlipPace, AskingForTwoVblanksIsAThirtyFpsTitleOnceItSettles) {
    FlipPace pace;
    EXPECT_EQ(pace.vblanks(), 1);
    frames(pace, FlipPace::kSettleFlips - 1, 2);
    EXPECT_EQ(pace.vblanks(), 1);
    frames(pace, 1, 2);
    EXPECT_EQ(pace.vblanks(), 2);
}

TEST(FlipPace, OneFastFrameEndsItAtOnce) {
    FlipPace pace;
    frames(pace, 2 * FlipPace::kSettleFlips, 2);
    ASSERT_EQ(pace.vblanks(), 2);
    frames(pace, 1, 1);
    EXPECT_EQ(pace.vblanks(), 1);
    // the window the fast frame fell into does not count as 30 fps either
    frames(pace, FlipPace::kSettleFlips - 1, 2);
    EXPECT_EQ(pace.vblanks(), 1);
    frames(pace, FlipPace::kSettleFlips, 2);
    EXPECT_EQ(pace.vblanks(), 2);
}

TEST(FlipPace, NoWaitOrALongPauseIsNotAFrameRate) {
    FlipPace pace;
    for (int i = 0; i < 100; i++)
        pace.flipped();
    EXPECT_EQ(pace.vblanks(), 1);
    frames(pace, 100, 60);
    EXPECT_EQ(pace.vblanks(), 1);
}

TEST(FlipPace, TheLongestWaitOfAFrameCounts) {
    FlipPace pace;
    for (int i = 0; i < FlipPace::kSettleFlips; i++) {
        pace.waits(1); // another thread follows every vblank
        pace.waits(2);
        pace.waits(1);
        pace.flipped();
    }
    EXPECT_EQ(pace.vblanks(), 2);
}

TEST(AdpfTarget, FollowsTheGameAndTheFrameLimit) {
    EXPECT_EQ(TargetFrameNs(60, 0), 16'666'666);
    EXPECT_EQ(TargetFrameNs(60, 0, 2), 33'333'333);
    EXPECT_EQ(TargetFrameNs(60, 30, 1), 33'333'333);
    EXPECT_EQ(TargetFrameNs(60, 60, 2), 33'333'333); // the limit does not make a 30 fps title faster
    EXPECT_EQ(TargetFrameNs(60, 20, 2), renderer::adpf::kMaxTargetNs);
    EXPECT_EQ(TargetFrameNs(60, 0, 4), renderer::adpf::kMaxTargetNs);
    EXPECT_EQ(TargetFrameNs(0, 0, 2), 33'333'333);
}
