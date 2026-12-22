// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#pragma once

// Guest thread scheduler: which guest threads may execute guest code at a given moment.
// Header-only so the host tests (app/src/test/core-host) exercise the production code.
//
// The model follows the Vita kernel for a game process:
//  - the game's threads share the three user cores (SCE_KERNEL_CPU_MASK_USER_0..2, 0x10000..0x40000);
//    an affinity mask restricts a thread to some of them, 0 (the default mask) allows all three;
//  - a free core always goes to the highest-priority ready thread allowed on it (lower value = higher
//    priority), threads of equal priority in FIFO order;
//  - a thread that becomes ready (start, wakeup, end of a wait or delay) joins the back of its priority;
//  - a thread preempted by a higher-priority one keeps its place at the front of its priority;
//  - a thread blocked in file I/O does not occupy its core.
// Host-side values that are not Vita constants (how long a holder runs before it may be preempted, the
// equal-priority rotation, the recheck period) live in Timing and are provisional.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <vector>

namespace guest_sched {

constexpr int USER_CORES = 3;
constexpr uint32_t ALL_USER_CORES = (1u << USER_CORES) - 1;
constexpr int NO_WAITER = 256; // above every thread priority

// Affinity mask of sceKernelCreateThread/ChangeThreadCpuAffinityMask -> set of user cores (bit n = core n).
// An empty set (a mask naming only the system core) is not scheduled here.
constexpr uint32_t user_cores_of(int32_t affinity_mask) {
    if (affinity_mask == 0)
        return ALL_USER_CORES;
    return (static_cast<uint32_t>(affinity_mask) >> 16) & ALL_USER_CORES;
}

enum class Requeue : uint8_t {
    Back, // became ready (new, woken up, timeslice over)
    Front // preempted: resumes before the other threads of its priority
};

using Clock = std::chrono::steady_clock;

struct Timing {
    // provisional (host): a holder is only preempted after running this long, so a busy core does not
    // bounce between threads on every guest instruction batch
    Clock::duration min_slice = std::chrono::microseconds(50);
    // provisional (host): equal-priority threads waiting for a core get it after this long
    Clock::duration timeslice = std::chrono::microseconds(250);
    // how often a waiter re-asks a holder that has not reached a yield point yet; a waiter that asked
    // nobody to stop sleeps until something changes
    Clock::duration recheck = std::chrono::microseconds(50);
    // provisional (host): blocking host work shorter than this keeps the core, see begin_host_work
    Clock::duration host_work_grace = std::chrono::microseconds(50);
};

class Scheduler {
public:
    using StopFn = void (*)(void *cpu);

    explicit Scheduler(StopFn stop, Timing timing = {})
        : stop_(stop)
        , timing_(timing) {}

    // Blocks until the thread owns one of `cores`; returns that core.
    int acquire(void *cpu, int priority, uint32_t cores, Requeue where, const char *name = nullptr, int id = 0) {
        std::unique_lock<std::mutex> lock(mutex_);
        Waiter self{ cpu, priority, cores, where == Requeue::Front ? --front_seq_ : ++back_seq_, name, id };
        ready_.insert(std::upper_bound(ready_.begin(), ready_.end(), &self, ready_before), &self);
        dispatch_locked();
        if (self.granted >= 0)
            return self.granted;
        while (self.granted < 0) {
            const auto now = Clock::now();
            if (reclaim_host_work_locked(self.cores, now)) {
                dispatch_locked(); // to the best waiter of that core, not necessarily this one
                continue;
            }
            self.wake_at = std::min(preempt_for_locked(self, now), host_work_deadline_locked(self.cores));
            if (self.wake_at == Clock::time_point::max())
                self.cv.wait(lock);
            else
                self.cv.wait_for(lock, self.wake_at - now);
        }
        // got another core than the one it asked for: that holder runs on, a later waiter may preempt it
        if (self.victim_core >= 0 && cores_[self.victim_core].cpu == self.victim_cpu) {
            cores_[self.victim_core].preempt_requested = false;
            wake_outranking_locked(self.victim_core);
        }
        // it may have been the one watching over a core that is in host work
        for (int c = 0; c < USER_CORES; c++) {
            if (cores_[c].cpu && cores_[c].in_host_work)
                wake_best_locked(c, cores_[c].host_work_since + timing_.host_work_grace);
        }
        return self.granted;
    }

    // With `cpu`, only gives up the core when that thread still holds it.
    void release(int core, const void *cpu = nullptr) {
        if (core < 0 || core >= USER_CORES)
            return;
        const std::lock_guard<std::mutex> lock(mutex_);
        if (cpu && cores_[core].cpu != cpu)
            return;
        cores_[core] = {};
        dispatch_locked();
    }

    // The holder of `core` starts host work that may block (file I/O). Most of it (a small read from the
    // page cache) is over sooner than a core changes hands, so the thread keeps the core at first; a ready
    // thread that finds the work older than host_work_grace takes the core over: the best one waiting
    // for this core is told to look again at that moment.
    void begin_host_work(int core, const void *cpu) {
        if (core < 0 || core >= USER_CORES)
            return;
        const std::lock_guard<std::mutex> lock(mutex_);
        Holder &h = cores_[core];
        if (h.cpu != cpu)
            return;
        h.in_host_work = true;
        h.host_work_since = Clock::now();
        wake_best_locked(core, h.host_work_since + timing_.host_work_grace);
    }

    // False when the core was taken over meanwhile: the thread has to acquire one again.
    bool end_host_work(int core, const void *cpu) {
        if (core < 0 || core >= USER_CORES)
            return false;
        const std::lock_guard<std::mutex> lock(mutex_);
        if (cores_[core].cpu != cpu)
            return false;
        cores_[core].in_host_work = false;
        return true;
    }

    // Without a lock: could should_yield say yes? The holder of `core` asks after every guest call, so a thread that
    // waits for another core, or whose turn has not come yet, must not cost it anything.
    bool may_have_to_yield(int core, int priority, Clock::time_point slice_start) const {
        const int best = best_waiter_[core].load(std::memory_order_relaxed);
        return best < priority || (best == priority && Clock::now() - slice_start >= timing_.timeslice);
    }

    // Called by the holder of `core` between guest runs. True when it has to give the core up: a ready
    // thread of higher priority may run there (where = Front), or its timeslice is over and a thread of
    // the same priority waits for that core (where = Back).
    bool should_yield(int core, int priority, Clock::time_point slice_start, Clock::time_point now, Requeue &where) const {
        if (best_waiter_[core].load(std::memory_order_relaxed) > priority)
            return false;
        const std::lock_guard<std::mutex> lock(mutex_);
        bool equal_waiting = false;
        for (const Waiter *w : ready_) {
            if (w->priority > priority)
                break;
            if (!(w->cores & (1u << core)))
                continue;
            if (w->priority < priority) {
                where = Requeue::Front;
                return true;
            }
            equal_waiting = true;
        }
        if (equal_waiting && now - slice_start >= timing_.timeslice) {
            where = Requeue::Back;
            return true;
        }
        return false;
    }

    struct HolderInfo {
        bool found = false;
        const char *name = nullptr;
        int id = 0;
        int priority = 0;
    };

    // Drops whatever core `cpu` holds (thread destroyed without releasing).
    HolderInfo forget(void *cpu) {
        const std::lock_guard<std::mutex> lock(mutex_);
        for (Holder &h : cores_) {
            if (h.cpu == cpu) {
                const HolderInfo info{ true, h.name, h.id, h.priority };
                h = {};
                dispatch_locked();
                return info;
            }
        }
        return {};
    }

    // Clears every holder after all guest threads of a process were joined. Returns the number of
    // holders and waiters that were left over.
    int reset() {
        const std::lock_guard<std::mutex> lock(mutex_);
        int leaked = static_cast<int>(ready_.size());
        for (Holder &h : cores_) {
            leaked += h.cpu != nullptr;
            h = {};
        }
        // a waiter still blocked here belongs to a thread that is being torn down: let it through
        dispatch_locked();
        return leaked;
    }

    int running() const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return static_cast<int>(std::count_if(cores_.begin(), cores_.end(), [](const Holder &h) { return h.cpu != nullptr; }));
    }

    int waiting() const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return static_cast<int>(ready_.size());
    }

    void *holder(int core) const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return core >= 0 && core < USER_CORES ? cores_[core].cpu : nullptr;
    }

private:
    struct Waiter {
        void *cpu;
        int priority;
        uint32_t cores;
        int64_t order;
        const char *name;
        int id;
        int granted = -1;
        int victim_core = -1;
        void *victim_cpu = nullptr;
        // when it looks again by itself; max: only when it is woken
        Clock::time_point wake_at = Clock::time_point::max();
        std::condition_variable cv;
    };

    struct Holder {
        void *cpu = nullptr;
        int priority = 0;
        Clock::time_point since{};
        bool preempt_requested = false;
        const char *name = nullptr;
        int id = 0;
        bool in_host_work = false;
        Clock::time_point host_work_since{};
    };

    static bool ready_before(const Waiter *a, const Waiter *b) {
        return a->priority != b->priority ? a->priority < b->priority : a->order < b->order;
    }

    void dispatch_locked() {
        const auto now = Clock::now();
        for (auto it = ready_.begin(); it != ready_.end();) {
            Waiter &w = **it;
            int core = -1;
            for (int c = 0; c < USER_CORES; c++) {
                if ((w.cores & (1u << c)) && !cores_[c].cpu) {
                    core = c;
                    break;
                }
            }
            if (core < 0) {
                ++it;
                continue;
            }
            cores_[core] = { w.cpu, w.priority, now, false, w.name, w.id, false, {} };
            w.granted = core;
            w.cv.notify_one(); // under the lock: the waiter lives on the stack of the thread that waits
            it = ready_.erase(it);
        }
        for (int c = 0; c < USER_CORES; c++) {
            const auto best = std::find_if(ready_.begin(), ready_.end(), [c](const Waiter *w) { return (w->cores & (1u << c)) != 0; });
            best_waiter_[c].store(best == ready_.end() ? NO_WAITER : (*best)->priority, std::memory_order_relaxed);
        }
    }

    // Lets the best thread waiting for `core` look at it again, unless it does so by `deadline` anyway.
    void wake_best_locked(int core, Clock::time_point deadline) {
        for (Waiter *w : ready_) {
            if (!(w->cores & (1u << core)))
                continue;
            if (w->wake_at > deadline) {
                w->wake_at = deadline;
                w->cv.notify_one();
            }
            return;
        }
    }

    // The holder of `core` can be preempted again: every thread it is in the way of looks at it once more.
    void wake_outranking_locked(int core) {
        for (Waiter *w : ready_) {
            if (w->priority >= cores_[core].priority)
                return;
            if (w->cores & (1u << core))
                w->cv.notify_one();
        }
    }

    // When the first of `cores` that is in host work may be taken over.
    Clock::time_point host_work_deadline_locked(uint32_t cores) const {
        auto deadline = Clock::time_point::max();
        for (int c = 0; c < USER_CORES; c++) {
            const Holder &h = cores_[c];
            if ((cores & (1u << c)) && h.cpu && h.in_host_work)
                deadline = std::min(deadline, h.host_work_since + timing_.host_work_grace);
        }
        return deadline;
    }

    // Frees one of `cores` whose holder has been in blocking host work for longer than the grace period.
    bool reclaim_host_work_locked(uint32_t cores, Clock::time_point now) {
        for (int c = 0; c < USER_CORES; c++) {
            Holder &h = cores_[c];
            if ((cores & (1u << c)) && h.cpu && h.in_host_work && now - h.host_work_since >= timing_.host_work_grace) {
                h = {};
                return true;
            }
        }
        return false;
    }

    // Asks the lowest-priority holder this waiter outranks (on a core it may use) to stop. Each waiter
    // claims at most one holder, so two waiters preempt two holders and one waiter never more than one.
    // Returns when to look again; max when there is nobody to ask, a freed core is handed over anyway.
    Clock::time_point preempt_for_locked(Waiter &w, Clock::time_point now) {
        if (w.victim_core >= 0) {
            const Holder &h = cores_[w.victim_core];
            if (h.cpu == w.victim_cpu && h.preempt_requested) {
                // still running: it may not have been in guest code when it was asked, ask again
                stop_(h.cpu);
                return now + timing_.recheck;
            }
            w.victim_core = -1;
            w.victim_cpu = nullptr;
        }
        int victim = -1;
        for (int c = 0; c < USER_CORES; c++) {
            const Holder &h = cores_[c];
            if (!(w.cores & (1u << c)) || !h.cpu || h.priority <= w.priority || h.preempt_requested)
                continue;
            if (victim < 0 || h.priority > cores_[victim].priority)
                victim = c;
        }
        if (victim < 0)
            return Clock::time_point::max();
        if (now - cores_[victim].since < timing_.min_slice)
            return cores_[victim].since + timing_.min_slice;
        cores_[victim].preempt_requested = true;
        w.victim_core = victim;
        w.victim_cpu = cores_[victim].cpu;
        stop_(cores_[victim].cpu);
        return now + timing_.recheck;
    }

    StopFn stop_;
    Timing timing_;
    mutable std::mutex mutex_;
    std::array<Holder, USER_CORES> cores_{};
    std::vector<Waiter *> ready_;
    int64_t back_seq_ = 0;
    int64_t front_seq_ = 0;
    // priority of the best thread waiting for each core
    std::array<std::atomic<int>, USER_CORES> best_waiter_{ NO_WAITER, NO_WAITER, NO_WAITER };
};

} // namespace guest_sched
