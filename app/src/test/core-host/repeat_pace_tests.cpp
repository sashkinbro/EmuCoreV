// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>
#include <renderer/repeat_pace.h>

using renderer::RepeatPace;
using namespace std::chrono_literals;

namespace {
struct Seen {
    int repeats = 0, flips = 0;
};
// A window over a game for two seconds of vblanks. The game needs `work` of the render thread for a frame, a repeat takes `cost` of it.
Seen window(std::chrono::microseconds flip, std::chrono::microseconds work = 0us, std::chrono::microseconds cost = 0us) {
    RepeatPace pace;
    const auto start = RepeatPace::Clock::now();
    auto next_flip = start, next_vblank = start;
    auto left = work;
    Seen seen;
    for (auto now = start; now < start + 2s;) {
        while (now >= next_vblank) {
            pace.request();
            next_vblank += 16667us;
        }
        if (now >= next_flip && left <= 0us) {
            pace.showing(now, true);
            pace.shown(now);
            seen.flips++;
            next_flip = std::max(next_flip + flip, now);
            left = work;
        } else if (pace.due(now)) {
            pace.showing(now, false);
            now += cost;
            pace.shown(now);
            seen.repeats++;
        }
        now += 500us;
        left -= 500us;
    }
    return seen;
}
} // namespace

TEST(RepeatPace, AWindowOverARunningGameAddsNoPictures) {
    EXPECT_EQ(window(16667us).repeats, 0);
    EXPECT_EQ(window(20000us).repeats, 0);
    EXPECT_LE(window(33333us).repeats, 1) << "a game with 30 frames a second";
    EXPECT_LE(window(50000us).repeats, 1) << "a game with 20 frames a second";
}

TEST(RepeatPace, AWindowOverAGameThatStandsStillIsStillDrawn) {
    const int shown = window(10s).repeats;
    EXPECT_GE(shown, 50);
    EXPECT_LE(shown, 80);
}

// the save dialog on a Snapdragon 662: a picture of it took 34 ms and the game behind it fell to one frame a second
TEST(RepeatPace, AnExpensiveWindowLeavesTheGameItsTime) {
    const Seen seen = window(33333us, 20000us, 34000us);
    EXPECT_GE(seen.flips, 50);
    const Seen heavy = window(33333us, 90000us, 34000us);
    EXPECT_GE(heavy.flips, 12) << "22 would be possible without the window";
    EXPECT_GE(heavy.flips + heavy.repeats, 15) << "and the window still moves: a flip carries it along";
}

TEST(RepeatPace, NothingIsShownWithoutARequest) {
    RepeatPace pace;
    const auto now = RepeatPace::Clock::now();
    pace.showing(now, false);
    pace.shown(now);
    EXPECT_FALSE(pace.due(now + 1s));
    pace.request();
    EXPECT_FALSE(pace.due(now + 20ms));
    EXPECT_TRUE(pace.due(now + 25ms)); // kept until it is shown
    pace.showing(now + 25ms, false);
    EXPECT_FALSE(pace.due(now + 1s));
}
