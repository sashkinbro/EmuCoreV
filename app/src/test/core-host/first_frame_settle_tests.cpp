// EmuCoreV project
// Host proofs for the readiness rule of a loaded state's first frames (renderer/first_frame_settle.h) and the held-back guest clock
// (util/guest_clock.h). Pure logic, no GPU.
#include <renderer/first_frame_settle.h>
#include <util/guest_clock.h>

#include <gtest/gtest.h>

using renderer::FirstFrameSettle;

namespace {
// cumulative counters: pipelines, textures, images, guest code
FirstFrameSettle::Sample sample(uint64_t pipelines, uint64_t textures, uint64_t images, uint64_t code, uint64_t fresh, bool keeping_up = true, uint32_t busy = 0) {
    FirstFrameSettle::Sample s;
    s.pipelines = pipelines;
    s.counts = { textures, images, code };
    s.fresh_frames = fresh;
    s.gpu_keeping_up = keeping_up;
    s.busy = busy;
    return s;
}
} // namespace

TEST(FirstFrameSettle, SteadyDribbleAfterABurstSettles) {
    FirstFrameSettle settle;
    EXPECT_FALSE(settle.frame(sample(0, 0, 0, 0, 1)));               // baseline
    EXPECT_FALSE(settle.frame(sample(94, 261, 283, 573288, 2, false))); // the burst of the first frame
    // later frames create 3 textures, 3 images and translate a little code each: that is what a running game does
    EXPECT_FALSE(settle.frame(sample(94, 264, 286, 580000, 3)));
    EXPECT_FALSE(settle.frame(sample(94, 267, 289, 584000, 4)));
    EXPECT_TRUE(settle.frame(sample(94, 270, 292, 590000, 5)));
}

TEST(FirstFrameSettle, PipelineOrBusyOrLaggingGpuIsNeverQuiet) {
    FirstFrameSettle settle;
    settle.frame(sample(0, 0, 0, 0, 1));
    uint64_t p = 0;
    for (uint64_t i = 2; i < 30; ++i) {
        EXPECT_FALSE(settle.frame(sample(++p, 0, 0, 0, i)));          // a pipeline was compiled
        EXPECT_FALSE(settle.frame(sample(p, 0, 0, 0, i, true, 1)));   // still preparing
        EXPECT_FALSE(settle.frame(sample(p, 0, 0, 0, i, false)));     // GPU behind
    }
}

TEST(FirstFrameSettle, StillBurstingIsNotQuiet) {
    FirstFrameSettle settle;
    settle.frame(sample(0, 0, 0, 0, 1));
    settle.frame(sample(0, 100, 100, 100000, 2));
    for (uint64_t i = 3; i < 10; ++i)
        EXPECT_FALSE(settle.frame(sample(0, 100 + (i - 2) * 80, 100 + (i - 2) * 80, 100000 + (i - 2) * 80000, i)));
}

TEST(FirstFrameSettle, TheSamePictureAFewTimesDoesNotSettle) {
    FirstFrameSettle settle;
    settle.frame(sample(0, 0, 0, 0, 1));
    for (int i = 0; i < 30; ++i)
        EXPECT_FALSE(settle.frame(sample(0, 0, 0, 0, 1)));
}

// saved in a menu or behind a system dialog: the game shows nothing new until the player presses something, and the player was not let in
TEST(FirstFrameSettle, AGameThatStandsStillIsReadyAfterAboutASecond) {
    FirstFrameSettle settle;
    settle.frame(sample(0, 0, 0, 0, 1));
    int shown = 0;
    while (shown < 200 && !settle.frame(sample(0, 0, 0, 0, 1)))
        ++shown;
    EXPECT_GE(shown, 30);
    EXPECT_LE(shown, 60);
}

TEST(FirstFrameSettle, AStandingPictureWithWorkLeftIsNotReady) {
    FirstFrameSettle settle;
    settle.frame(sample(0, 0, 0, 0, 1));
    for (uint64_t i = 1; i < 200; ++i)
        EXPECT_FALSE(settle.frame(sample(i, 0, 0, 0, 1)));
}

TEST(GuestClock, FrozenClockOnlyMovesWhenStepped) {
    const uint64_t before = guest_clock::now_us();
    guest_clock::freeze();
    const uint64_t frozen = guest_clock::now_us();
    EXPECT_GE(frozen, before);
    EXPECT_EQ(guest_clock::now_us(), frozen);
    guest_clock::advance(16667);
    EXPECT_EQ(guest_clock::now_us(), frozen + 16667);
    guest_clock::thaw();
    const uint64_t after = guest_clock::now_us();
    EXPECT_GE(after, frozen + 16667);
    EXPECT_LT(after, frozen + 16667 + 1'000'000); // the time spent frozen is not seen
}
