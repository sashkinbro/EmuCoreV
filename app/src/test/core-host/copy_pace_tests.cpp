// EmuCoreV project / Copyright (C) 2026 EmuCoreV team
#include <gtest/gtest.h>
#include <util/copy_pace.h>

using namespace copy_pace;

namespace {
// Copies `bytes` with a machine that needs no time for it; returns when the byte at `watched` was read, counted from the start
microseconds copy(CopyPace &pace, Clock::time_point &now, size_t bytes, size_t watched) {
    const auto start = now;
    microseconds seen{};
    pace.begin(now);
    for (size_t offset = 0; offset < bytes; offset += slice) {
        now += pace.before(offset, now);
        if (watched >= offset && watched < offset + slice)
            seen = std::chrono::duration_cast<microseconds>(now - start);
    }
    return seen;
}
} // namespace

TEST(CopyPace, TheEndOfALargeCopyIsReadAsLateAsOnTheConsole) {
    CopyPace pace;
    auto now = Clock::time_point{} + std::chrono::hours(1);
    // Injustice: 622 KB, the block that is still being unpacked begins 524 KB into it
    const auto seen = copy(pace, now, 0x97ec0, 0x97ec0 - 0x17ef8);
    EXPECT_GE(seen, microseconds(1100));
    EXPECT_LE(seen, microseconds(1500));
}

TEST(CopyPace, OneBurstIsBounded) {
    CopyPace pace;
    const auto start = Clock::time_point{} + std::chrono::hours(1);
    auto now = start;
    for (int i = 0; i < 500; i++)
        copy(pace, now, 1 << 20, 0);
    EXPECT_LE(now - start, burst_budget);
    EXPECT_GE(now - start, burst_budget - std::chrono::milliseconds(1));
    now += std::chrono::milliseconds(600);
    const auto again = now;
    copy(pace, now, 1 << 20, 0);
    EXPECT_GT(now - again, std::chrono::milliseconds(2));
}

TEST(CopyPace, ASlowMachineIsNotHeldBack) {
    CopyPace pace;
    const auto start = Clock::time_point{} + std::chrono::hours(1);
    pace.begin(start);
    for (size_t offset = 0; offset < (1u << 20); offset += slice)
        EXPECT_EQ(pace.before(offset, start + microseconds(offset / 300)), microseconds{}) << offset;
}
