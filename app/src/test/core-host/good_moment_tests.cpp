// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// A quick save that meets the game at a moment that cannot be stored looks for a better one instead of being refused.

#include <emucorev/savestate/good_moment.h>

#include <gtest/gtest.h>

#include <set>
#include <vector>

using namespace emucorev::savestate;
using namespace std::chrono_literals;

namespace {
struct Game {
    std::chrono::steady_clock::time_point time{};
    std::vector<std::chrono::milliseconds> ran;
    std::vector<Status> answers; // the last one stays
    std::chrono::milliseconds cost = 1ms;

    Result save() {
        return save_at_a_good_moment([&](const std::chrono::milliseconds run_first) {
            Result result;
            result.status = answers[std::min(ran.size(), answers.size() - 1)];
            ran.push_back(run_first);
            time += run_first + cost;
            return result; }, [&] { return time; });
    }
};
} // namespace

TEST(GoodMoment, TheUsualSaveIsMadeAtOnce) {
    Game game{ .answers = { Status::Ok } };
    EXPECT_TRUE(game.save().ok());
    ASSERT_EQ(game.ran.size(), 1u);
    EXPECT_EQ(game.ran[0], 0ms);
}

TEST(GoodMoment, ABadMomentPasses) {
    Game game{ .answers = { Status::InternalError, Status::InternalError, Status::Ok } };
    EXPECT_TRUE(game.save().ok());
    ASSERT_EQ(game.ran.size(), 3u);
    EXPECT_GT(game.ran[1], 0ms); // the game ran on meanwhile
    EXPECT_GT(game.ran[2], 0ms);
}

TEST(GoodMoment, NoSpaceOrNoSessionIsSaidAtOnce) {
    for (const Status status : { Status::IoError, Status::NotRunning }) {
        Game game{ .answers = { status } };
        EXPECT_EQ(game.save().status, status);
        EXPECT_EQ(game.ran.size(), 1u);
    }
}

TEST(GoodMoment, ItEnds) {
    Game never{ .answers = { Status::InternalError } };
    EXPECT_EQ(never.save().status, Status::InternalError);
    EXPECT_EQ(never.ran.size(), static_cast<size_t>(GOOD_MOMENT_TRIES));
    EXPECT_LT(never.time.time_since_epoch(), 1s);

    Game stuck{ .answers = { Status::InternalError }, .cost = 10s }; // a thread that does not stop
    EXPECT_EQ(stuck.save().status, Status::InternalError);
    EXPECT_EQ(stuck.ran.size(), 1u);
}

TEST(GoodMoment, TheStepsDiffer) {
    std::set<std::chrono::milliseconds> steps;
    for (int i = 0; i < GOOD_MOMENT_TRIES; i++)
        steps.insert(run_before_try(i));
    EXPECT_EQ(steps.size(), static_cast<size_t>(GOOD_MOMENT_TRIES));
}
