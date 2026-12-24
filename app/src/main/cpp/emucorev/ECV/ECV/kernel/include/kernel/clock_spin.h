// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>

// A game that paces its frames by asking for the time until enough of it has passed keeps a whole host core busy: heat and power that the GPU
// and the other threads need. Such a thread asks again right away, hundreds of times, with nothing done in between, and may sleep a little
// each time. A thread that works while it watches the clock leaves gaps and is never held.
class ClockSpin {
    uint64_t last = 0;
    uint32_t calls = 0;
    uint32_t slow_left = 0;

public:
    static constexpr uint64_t longest_gap_us = 1;
    static constexpr uint32_t calls_to_be_sure = 512;
    static constexpr uint32_t sleep_us = 50;
    // After a sleep the core is cold, its clock is low or it is another one: the first questions take longer although nothing is done between them
    static constexpr uint64_t longest_cold_gap_us = 12;
    static constexpr uint32_t cold_calls = 6;

    // True: only waiting. The caller sleeps and tells the time afterwards with `slept`.
    bool asked(const uint64_t now_us) {
        const uint64_t gap = now_us - last;
        last = now_us;
        if (gap <= longest_gap_us) {
            calls++;
        } else if (slow_left && gap <= longest_cold_gap_us) {
            slow_left--;
        } else {
            calls = 0;
            slow_left = 0;
        }
        return calls >= calls_to_be_sure;
    }

    // It has to go on asking for a while before it sleeps again
    void slept(const uint64_t now_us) {
        last = now_us;
        calls = calls_to_be_sure - 16;
        slow_left = cold_calls;
    }
};
