// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

// The proportions of the picture (renderer/screen_area.h). AspectRatioTest.kt holds the same list of names and the same areas.

#include <renderer/screen_area.h>

#include <gtest/gtest.h>

namespace {
using namespace renderer::screen_area;

TEST(ScreenArea, TheConsolePictureFillsAScreenOfItsOwnProportions) {
    const auto area = area_of(960.f, 544.f, ratio_of("auto"));
    EXPECT_NEAR(area.x, 0.f, 0.01f);
    EXPECT_NEAR(area.y, 0.f, 0.01f);
    EXPECT_NEAR(area.width, 960.f, 0.01f);
    EXPECT_NEAR(area.height, 544.f, 0.01f);
}

TEST(ScreenArea, EveryChoiceKeepsItsProportionsInTheMiddleOfEveryScreen) {
    constexpr float screens[][2] = { { 1920, 1080 }, { 3200, 2000 }, { 2712, 1220 }, { 640, 480 }, { 1080, 2400 } };
    for (const auto &choice : CHOICES)
        for (const auto &[width, height] : screens) {
            const auto area = area_of(width, height, choice.ratio);
            EXPECT_NEAR(area.x * 2 + area.width, width, 0.5f) << choice.name;
            EXPECT_NEAR(area.y * 2 + area.height, height, 0.5f) << choice.name;
            EXPECT_GE(area.x, 0.f) << choice.name;
            EXPECT_GE(area.y, 0.f) << choice.name;
            EXPECT_TRUE(area.width > width - 0.5f || area.height > height - 0.5f) << choice.name << ": room is left on both sides";
            if (choice.ratio != FILL)
                EXPECT_NEAR(area.width / area.height, choice.ratio, 0.001f) << choice.name;
        }
}

TEST(ScreenArea, StretchIsTheWholeScreenAndAnUnknownNameIsTheConsole) {
    const auto area = area_of(2400.f, 1080.f, ratio_of("stretch"));
    EXPECT_EQ(area.width, 2400.f);
    EXPECT_EQ(area.height, 1080.f);
    EXPECT_EQ(ratio_of(""), VITA);
    EXPECT_EQ(ratio_of("something"), VITA);
}

TEST(ScreenArea, NoScreenNoArea) {
    EXPECT_EQ(area_of(0.f, 1080.f, VITA).width, 0.f);
    EXPECT_EQ(area_of(1920.f, 0.f, VITA).height, 0.f);
}

} // namespace
