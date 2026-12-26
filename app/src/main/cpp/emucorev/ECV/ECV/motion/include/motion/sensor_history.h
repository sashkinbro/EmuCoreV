// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <motion/motion.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

// The samples sceMotionGetSensorState gives back: the newest first, each older one with a counter less by one. The console takes
// one every 2 ms and answers up to 64 at once. The caller owns the lock of the motion state.
class SensorHistory {
public:
    static constexpr std::size_t capacity = 64;
    static constexpr std::uint32_t period_us = 2000;

    void clear() { count = 0; }
    bool empty() const { return count == 0; }

    void push(const SceMotionSensorState &sample) {
        next = (next + 1) % capacity;
        samples[next] = sample;
        count = std::min(count + 1, capacity);
    }

    // Fills all `wanted` records (1 to 64) of a history that is not empty; where it does not reach so far back, the oldest one stands.
    void read(SceMotionSensorState *out, std::size_t wanted) const {
        for (std::size_t i = 0; i < wanted; i++)
            out[i] = samples[(next + capacity - std::min(i, count - 1)) % capacity];
    }

    // The same for a device at rest, which has no samples of its own: `newest` and the ones 2 ms apart before it.
    static void read_resting(SceMotionSensorState *out, std::size_t wanted, const SceMotionSensorState &newest) {
        for (std::size_t i = 0; i < wanted; i++) {
            out[i] = newest;
            out[i].hostTimestamp -= std::min<SceUInt64>(i * period_us, newest.hostTimestamp);
            out[i].timestamp = static_cast<SceUInt32>(out[i].hostTimestamp);
            out[i].counter -= std::min(static_cast<SceUInt32>(i), newest.counter);
        }
    }

private:
    std::array<SceMotionSensorState, capacity> samples{};
    std::size_t next = 0, count = 0;
};
