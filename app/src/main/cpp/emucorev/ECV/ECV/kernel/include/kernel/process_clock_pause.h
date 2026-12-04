#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>

// The host menu and save-state drain must not advance the guest process clock.
// Wall-clock RTC remains independent. Snapshots encode this as an adjusted start
// tick, so the existing process-clock archive format remains sufficient.
class ProcessClockPause {
    std::mutex mutex;
    std::optional<uint64_t> pause_start;
    uint64_t start_tick = 0;
    // Readers only need the locked state while paused or when the start tick is zero.
    std::atomic<uint64_t> running_start_tick{ 0 };

    uint64_t paused_duration(uint64_t now) const {
        return pause_start && now > *pause_start ? now - *pause_start : 0;
    }

public:
    void set_paused(bool paused, uint64_t now) {
        const std::lock_guard lock(mutex);
        if (paused) {
            if (!pause_start) {
                running_start_tick.store(0, std::memory_order_relaxed);
                pause_start = now;
            }
        } else if (pause_start) {
            start_tick += paused_duration(now);
            pause_start.reset();
            running_start_tick.store(start_tick, std::memory_order_relaxed);
        }
    }

    // While paused for a loaded state's warm-up the clock is stepped by the game's frame period instead of standing still:
    // a game that waits for its process time to pass keeps running, and the preparation time is never seen by it.
    void advance(uint64_t us) {
        const std::lock_guard lock(mutex);
        if (pause_start && start_tick >= us)
            start_tick -= us;
    }

    uint64_t effective_start(uint64_t now) {
        if (const uint64_t running_start = running_start_tick.load(std::memory_order_relaxed))
            return running_start;
        const std::lock_guard lock(mutex);
        return start_tick + paused_duration(now);
    }

    uint64_t raw_start() {
        if (const uint64_t running_start = running_start_tick.load(std::memory_order_relaxed))
            return running_start;
        const std::lock_guard lock(mutex);
        return start_tick;
    }

    // A new guest process starts with a running clock. A session stopped while the
    // host menu paused it must not hand that pause to the next process: the old
    // pause_start would freeze process time there (B151).
    void reset(uint64_t value = 0) {
        const std::lock_guard lock(mutex);
        pause_start.reset();
        start_tick = value;
        running_start_tick.store(value, std::memory_order_relaxed);
    }

    bool paused() {
        const std::lock_guard lock(mutex);
        return pause_start.has_value();
    }

    // A loaded clock has already been rebased to 'now'. Only future paused
    // time belongs to the new clock, even if the menu stayed open while loading.
    void restore_start(uint64_t value, std::optional<uint64_t> now = std::nullopt) {
        const std::lock_guard lock(mutex);
        start_tick = value;
        if (pause_start) {
            if (now)
                pause_start = *now;
        } else {
            running_start_tick.store(value, std::memory_order_relaxed);
        }
    }
};
