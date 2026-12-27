// EmuCoreV project / Copyright (C) 2026 EmuCoreV team
#include <gtest/gtest.h>
#include <io/storage_pace.h>

using namespace storage_pace;
using std::chrono::milliseconds;

namespace {
const Clock::time_point start = Clock::time_point{} + std::chrono::hours(1);

// `count` reads of `bytes`, each taking `took`, `gap` apart; returns the total time held back
microseconds run(ReadPace &pace, Clock::time_point &now, int count, int64_t bytes, microseconds took, microseconds gap = {}) {
    microseconds held{};
    for (int i = 0; i < count; i++) {
        const auto hold = pace.after_read(now, now + took, bytes);
        held += hold;
        now += took + hold + gap;
    }
    return held;
}
} // namespace

TEST(StoragePace, ALoadingThreadTakesAsLongAsOnTheConsole) {
    ReadPace pace;
    auto now = start;
    // Plants vs. Zombies: 3.2 MB in 32 KB pieces
    const auto held = run(pace, now, 100, 0x8000, microseconds(16));
    EXPECT_GT(now - start, milliseconds(160));
    EXPECT_LE(held, microseconds(100 * 0x8000 / bytes_per_us));
}

TEST(StoragePace, ALongLoadIsHeldBackOnlyOnce) {
    ReadPace pace;
    auto now = start;
    EXPECT_EQ(run(pace, now, 4000, 0x10000, microseconds(40)), burst_budget);
    EXPECT_EQ(run(pace, now, 1000, 0x10000, microseconds(40)), microseconds{});
    now += milliseconds(600);
    EXPECT_GT(run(pace, now, 10, 0x10000, microseconds(40)), microseconds{});
}

TEST(StoragePace, OneHugeReadIsBounded) {
    ReadPace pace;
    EXPECT_EQ(pace.after_read(start, start + milliseconds(30), 100 << 20), burst_budget);
}

TEST(StoragePace, SmallReadsPerFrameNeverSleep) {
    ReadPace pace;
    auto now = start;
    // 1 KB per frame: the storage has the rest of the frame for it
    for (int i = 0; i < 200; i++)
        EXPECT_EQ(run(pace, now, 1, 1024, microseconds(10), milliseconds(16)), microseconds{}) << i;
}

TEST(StoragePace, SlowHostStorageAndFailedReadsAddNothing) {
    ReadPace pace;
    auto now = start;
    EXPECT_EQ(run(pace, now, 50, 0x8000, milliseconds(3)), microseconds{});
    EXPECT_EQ(pace.after_read(now, now + microseconds(5), -1), microseconds{});
    EXPECT_EQ(pace.after_read(now, now + microseconds(5), 0), microseconds{});
}

// The licence screen of FIFA 13 runs for 315 pictures; what loads behind it must take longer, on however fast a phone
TEST(StoragePace, TheStartOfFifa13TakesLongerThanItsLicenceScreen) {
    for (const std::string_view title : { "PCSB00170", "PCSE00093" }) {
        const Pace pace = pace_of(title, 600);
        ReadPace reads;
        auto now = start;
        for (int i = 0; i < 26 * 16; i++) {
            const auto took = microseconds(5);
            now += took + reads.after_read(now, now + took, 0x10000, pace.bytes_per_us, pace.burst_budget);
        }
        EXPECT_GT(now - start, milliseconds(315 * 1000 / 60 + 500)) << title;
        EXPECT_LT(now - start, milliseconds(8000)) << title;
    }
}

TEST(StoragePace, OnlyTheStartOfThatGameIsSlow) {
    EXPECT_EQ(pace_of("PCSB00170", start_vblanks).bytes_per_us, bytes_per_us);
    EXPECT_EQ(pace_of("PCSB00170", start_vblanks).burst_budget, burst_budget);
    for (const std::string_view title : { "PCSB00603", "PCSE00011", "", "PCSB0017" }) {
        EXPECT_EQ(pace_of(title, 0).bytes_per_us, bytes_per_us) << title;
        EXPECT_EQ(pace_of(title, 0).burst_budget, burst_budget) << title;
    }
}
