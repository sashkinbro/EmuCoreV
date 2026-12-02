// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// Every thread that ever set each event flag (the provable-cycle breaker needs "who could wake this"). Recording is idempotent, so a
// thread-local list of the last pairs seen skips the global mutex and set insertion for the usual repeated setter. Header-only and
// free of kernel types so a host test covers it.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <set>
#include <unordered_map>

class EventFlagSetterHistory {
public:
    using Map = std::unordered_map<int32_t, std::set<int32_t>>;

    void record(const int32_t evf, const int32_t thread) {
        if (thread <= 0)
            return;
        Recent &recent = thread_recent();
        const uint64_t epoch = epoch_.load(std::memory_order_acquire);
        if (recent.owner != id_ || recent.epoch != epoch) {
            recent = Recent{};
            recent.owner = id_;
            recent.epoch = epoch;
        }
        for (size_t i = 0; i < recent_size; i++)
            if (recent.thread[i] == thread && recent.evf[i] == evf)
                return;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            history_[evf].insert(thread);
        }
        recent.evf[recent.next % recent_size] = evf;
        recent.thread[recent.next % recent_size] = thread;
        recent.next++;
    }

    void clear() {
        const std::lock_guard<std::mutex> lock(mutex_);
        history_.clear();
        // a pair remembered by any thread is gone from the history: it must be inserted again
        epoch_.fetch_add(1, std::memory_order_acq_rel);
    }

    Map snapshot() const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return history_;
    }

private:
    static constexpr size_t recent_size = 4;
    struct Recent {
        uint64_t owner = 0;
        uint64_t epoch = 0;
        int32_t evf[recent_size] = {};
        int32_t thread[recent_size] = {}; // 0 = empty slot (recorded threads are > 0)
        uint32_t next = 0;
    };
    static Recent &thread_recent() {
        static thread_local Recent recent;
        return recent;
    }
    static uint64_t next_id() {
        static std::atomic<uint64_t> counter{ 1 };
        return counter.fetch_add(1, std::memory_order_relaxed);
    }

    const uint64_t id_ = next_id();
    std::atomic<uint64_t> epoch_{ 0 };
    mutable std::mutex mutex_;
    Map history_;
};
