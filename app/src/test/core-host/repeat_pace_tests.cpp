// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>
#include <renderer/repeat_pace.h>

using renderer::RepeatPace;
using namespace std::chrono_literals;

namespace {
// a window over a game that flips every `flip`, for two seconds of vblanks: how many pictures are shown for the window alone
int repeats(std::chrono::microseconds flip) {
    RepeatPace pace;
    const auto start = RepeatPace::Clock::now();
    auto next_flip = start, next_vblank = start;
    int extra = 0;
    for (auto now = start; now < start + 2s; now += 500us) {
        if (now >= next_vblank) {
            pace.request();
            next_vblank += 16667us;
        }
        if (now >= next_flip) {
            pace.showing(now);
            next_flip += flip;
        } else if (pace.due(now)) {
            pace.showing(now);
            extra++;
        }
    }
    return extra;
}
} // namespace

TEST(RepeatPace, AWindowOverARunningGameAddsNoPictures) {
    EXPECT_EQ(repeats(16667us), 0);
    EXPECT_EQ(repeats(20000us), 0);
}

TEST(RepeatPace, AWindowOverAGameThatStandsStillIsStillDrawn) {
    const int shown = repeats(10s);
    EXPECT_GE(shown, 50);
    EXPECT_LE(shown, 80);
}

TEST(RepeatPace, NothingIsShownWithoutARequest) {
    RepeatPace pace;
    const auto now = RepeatPace::Clock::now();
    pace.showing(now);
    EXPECT_FALSE(pace.due(now + 1s));
    pace.request();
    EXPECT_FALSE(pace.due(now + 20ms));
    EXPECT_TRUE(pace.due(now + 25ms)); // kept until it is shown
    pace.showing(now + 25ms);
    EXPECT_FALSE(pace.due(now + 1s));
}
