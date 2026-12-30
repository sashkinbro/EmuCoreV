// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

// Size of a depth buffer in memory against the size of its picture (renderer/depth_samples.h)

#include <renderer/depth_samples.h>

#include <gtest/gtest.h>

using renderer::DepthSamples;

namespace {
constexpr bool averaged = false, per_sample = true;
}

TEST(DepthSamples, WithoutAntialiasingASampleIsAPixel) {
    for (const bool stored : { averaged, per_sample }) {
        const auto s = DepthSamples::of(SCE_GXM_MULTISAMPLE_NONE, stored);
        EXPECT_EQ(s.samples_across(960), 960u);
        EXPECT_EQ(s.samples_down(544), 544u);
        EXPECT_EQ(s.pixels_across(960), 960u);
        EXPECT_EQ(s.pixels_down(544), 544u);
    }
}

TEST(DepthSamples, AnAveragedSceneKeepsMoreSamplesThanItHasPixels) {
    const auto four = DepthSamples::of(SCE_GXM_MULTISAMPLE_4X, averaged);
    EXPECT_EQ(four.samples_across(960), 1920u);
    EXPECT_EQ(four.samples_down(544), 1088u);
    const auto two = DepthSamples::of(SCE_GXM_MULTISAMPLE_2X, averaged);
    EXPECT_EQ(two.samples_across(960), 960u);
    EXPECT_EQ(two.samples_down(544), 1088u);
}

// Army Corps of Hell: a scene of 600x340 with 4X stores its colours as 1200x680 and then reads its depth as 1200x680
TEST(DepthSamples, ASceneStoredSampleBySampleIsNotDoubledTwice) {
    const auto four = DepthSamples::of(SCE_GXM_MULTISAMPLE_4X, per_sample);
    EXPECT_EQ(four.samples_across(1200), 1200u);
    EXPECT_EQ(four.samples_down(680), 680u);
    EXPECT_EQ(four.pixels_across(1200), 1200u);
    EXPECT_EQ(four.pixels_down(680), 680u);
    // 2X has twice the rows only, the picture is drawn twice as wide too
    const auto two = DepthSamples::of(SCE_GXM_MULTISAMPLE_2X, per_sample);
    EXPECT_EQ(two.samples_across(1200), 600u);
    EXPECT_EQ(two.samples_down(680), 680u);
    EXPECT_EQ(two.pixels_across(600), 1200u);
    EXPECT_EQ(two.pixels_down(680), 680u);
}

// what a kept picture was drawn as is told from its size, at every upscaling
TEST(DepthSamples, AKeptPictureTellsHowItWasDrawn) {
    for (const auto mode : { SCE_GXM_MULTISAMPLE_NONE, SCE_GXM_MULTISAMPLE_2X, SCE_GXM_MULTISAMPLE_4X }) {
        for (const bool stored : { averaged, per_sample }) {
            for (const float upscale : { 0.5f, 0.75f, 1.f, 1.5f, 2.f, 3.f }) {
                SCOPED_TRACE(testing::Message() << int(mode) << (stored ? " per sample x" : " averaged x") << upscale);
                const auto drawn = DepthSamples::of(mode, stored);
                const uint32_t picture = static_cast<uint32_t>(680 * upscale);
                const uint32_t samples = drawn.samples_down(static_cast<uint32_t>(picture / upscale));
                const auto read = DepthSamples::of_picture(mode, picture, static_cast<uint32_t>(samples * upscale));
                EXPECT_EQ(read.across, drawn.across);
                EXPECT_EQ(read.down, drawn.down);
            }
        }
    }
}
