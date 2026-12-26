// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// The records of sceMotionGetSensorState: the newest first, counters without a gap, 2 ms apart at rest, as on the console (program twin45).

#include <motion/sensor_history.h>

#include <gtest/gtest.h>

#include <vector>

TEST(SensorHistory, GivesTheNewestFirstAndRepeatsTheOldestWhereItEnds) {
    SensorHistory history;
    EXPECT_TRUE(history.empty());
    std::vector<SceMotionSensorState> out(SensorHistory::capacity);
    for (SceUInt32 n = 1; n <= 200; n++) {
        SceMotionSensorState sample{};
        sample.counter = n;
        history.push(sample);
        history.read(out.data(), out.size());
        for (SceUInt32 i = 0; i < out.size(); i++)
            ASSERT_EQ(out[i].counter, n - std::min(i, std::min<SceUInt32>(n, 64) - 1)) << "after " << n << " samples, record " << i;
    }
    history.clear();
    EXPECT_TRUE(history.empty());
}

TEST(SensorHistory, ADeviceAtRestHasOneSampleEveryTwoMilliseconds) {
    SceMotionSensorState newest{};
    newest.hostTimestamp = 0x100000000ull + 5000;
    newest.timestamp = 5000;
    newest.counter = 70;
    std::vector<SceMotionSensorState> out(64);
    SensorHistory::read_resting(out.data(), out.size(), newest);
    for (SceUInt32 i = 0; i < 64; i++) {
        EXPECT_EQ(out[i].counter, 70 - i);
        EXPECT_EQ(out[i].hostTimestamp, newest.hostTimestamp - i * 2000);
        EXPECT_EQ(out[i].timestamp, static_cast<SceUInt32>(out[i].hostTimestamp));
    }
    newest.hostTimestamp = 3000; // the first moments do not go below zero
    newest.counter = 1;
    SensorHistory::read_resting(out.data(), out.size(), newest);
    EXPECT_EQ(out[1].hostTimestamp, 1000u);
    EXPECT_EQ(out[2].hostTimestamp, 0u);
    EXPECT_EQ(out[63].counter, 0u);
}
