// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// The compass of the console (program twin66): Reality Fighters asked for a calibration before every fight, as the field was never stable.

#include <motion/compass.h>

#include <gtest/gtest.h>

namespace {
constexpr Compass::Matrix kUnit{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
}

TEST(Compass, TheFieldIsStableASecondAfterItWasSwitchedOn) {
    Compass compass;
    EXPECT_FALSE(compass.is_on());
    EXPECT_FALSE(compass.is_stable(50'000'000)) << "nobody has switched it on";
    compass.switch_on(1'000);
    compass.switch_on(900'000); // again
    EXPECT_TRUE(compass.is_on());
    EXPECT_FALSE(compass.is_stable(431'000));
    EXPECT_TRUE(compass.is_stable(1'131'000));
    compass.switch_off(1'200'000);
    EXPECT_FALSE(compass.is_on());
    EXPECT_TRUE(compass.is_stable(1'800'000)) << "stays as it was on the console";
}

TEST(Compass, TheDirectionsAreThoseOfTheConsole) {
    // what the console gave for one position on a table; its north lay 61 degrees beside the one of the rotation
    const Compass::Matrix rotation{ .9892f, .1126f, -.0943f, 0, -.1124f, .1671f, -.9795f, 0, -.0945f, .9795f, .1780f, 0, 0, 0, 0, 1 };
    const float down[3]{ -.1141f, -.1607f, -.9804f };
    Compass compass;
    EXPECT_EQ(compass.north_east_down(rotation), kUnit);
    compass.switch_on(0);
    const Compass::Matrix ned = compass.north_east_down(rotation);
    for (int i = 0; i < 3; ++i) {
        EXPECT_NEAR(ned[8 + i], down[i], .01f);
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        EXPECT_NEAR(ned[j] * ned[4 + k] - ned[k] * ned[4 + j], down[i], .01f) << "north, east and down in this order";
        EXPECT_EQ(ned[i * 4 + 3], 0);
        EXPECT_EQ(ned[12 + i], 0);
    }
    EXPECT_EQ(ned[15], 1);
    // held upright the rear camera looks north, east is to the right
    const Compass::Matrix upright = compass.north_east_down(kUnit);
    EXPECT_EQ(upright, (Compass::Matrix{ 0, 0, -1, 0, 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 0, 1 }));
}

TEST(Compass, AQuickSaveKeepsIt) {
    Compass compass;
    compass.switch_on(0);
    Compass early, late;
    early.restore(compass.saved(10), 5'000'000);
    late.restore(compass.saved(2'000'000), 5'000'000);
    EXPECT_TRUE(early.is_on() && late.is_on());
    EXPECT_FALSE(early.is_stable(5'500'000));
    EXPECT_TRUE(early.is_stable(6'000'000));
    EXPECT_TRUE(late.is_stable(5'000'000));
}
