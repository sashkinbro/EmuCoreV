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
// The rules were taken from a real console (programs twin4, twin5 and twin32 of the lab, 2026-12-25):
//  - the game's threads share the three user cores (SCE_KERNEL_CPU_MASK_USER_0..2, 0x10000..0x40000);
//    an affinity mask restricts a thread to some of them, 0 (the default mask) allows all three;
//  - a free core always goes to the highest-priority ready thread allowed on it (lower value = higher
//    priority), threads of equal priority in FIFO order;
//  - of several free cores a thread gets the one it had last, when that one is free (so the workers of a game stay off the
//    core its main thread is pinned to);
//  - threads of equal priority never take turns by the clock: one that does not block keeps its core
//    (measured for 1.5 seconds, pinned threads and threads of the common queue alike);
//  - a thread becomes ready at the moment it is woken or started, and joins the back of its priority;
//  - when it finds no free core it takes the one of the least important holder it outranks, which need not
//    be the thread that woke it (of equally unimportant ones that on the last core); that holder goes to
//    the front of its priority;
//  - a new priority or affinity mask counts at once, for running and for ready threads;
//  - a thread blocked in file I/O does not occupy its core.
// One rule is ours. On the console a ready thread waits for ever when the threads on all cores never block (measured).
// Games come close to it: two threads spin until a third has finished its work, and the third core belongs to one that
// polls a file. There the work is always done in the pauses of a frame; here its first run takes longer, as its code has
// to be translated, and the game would stand still for good. So a thread that found no core for Timing::starved_after
// because of holders that have not blocked for as long gets one of their cores for Timing::relief.
// Host-side values that are not Vita constants live in Timing.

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

// Affinity mask of sceKernelCreateThread/ChangeThreadCpuAffinityMask -> set of user cores (bit n = core n).
// An empty set (a mask naming only the system core) is not scheduled here.
constexpr uint32_t user_cores_of(int32_t affinity_mask) {
    if (affinity_mask == 0)
        return ALL_USER_CORES;
    return (static_cast<uint32_t>(affinity_mask) >> 16) & ALL_USER_CORES;
}

enum class Requeue : uint8_t {
    Back, // became ready (new, woken up, moved to another core)
    Front // preempted: resumes before the other threads of its priority
};

using Clock = std::chrono::steady_clock;

struct Timing {
    // host: a holder that did not wake the outranking thread itself is only stopped after running this long,
    // so a busy core does not bounce between threads on every guest instruction batch
    Clock::duration min_slice = std::chrono::microseconds(50);
    // how often a waiter re-asks a holder that has not reached a yield point yet; a waiter that asked
    // nobody to stop sleeps until something changes
    Clock::duration recheck = std::chrono::microseconds(50);
    // host: blocking host work shorter than this keeps the core, see begin_host_work
    Clock::duration host_work_grace = std::chrono::microseconds(50);
    // no core for so long, only because the holders never block: it gets one for a moment
    Clock::duration starved_after = std::chrono::milliseconds(100);
    Clock::duration relief = std::chrono::milliseconds(2);
};

// One guest thread as the scheduler sees it. It belongs to the thread and must outlive its stay in the scheduler
// (forget() ends it). Everything but `active` is guarded by the scheduler's lock.
class Ticket {
public:
    Ticket() = default;
    Ticket(const Ticket &) = delete;
    Ticket &operator=(const Ticket &) = delete;

    void *cpu = nullptr; // what stops it; set before the thread is made ready the first time

    // It is ready or has a core. Written by others only while the thread itself is blocked.
    bool active() const { return active_.load(std::memory_order_acquire); }

    // The core it has, or the one it had last; -1: none yet.
    int last_core() const { return last_core_.load(std::memory_order_relaxed); }

private:
    friend class Scheduler;
    enum class State : uint8_t { Idle, Ready, Running };

    int priority_ = 0;
    int rank_ = 0; // the priority that counts: its own, or a better one while it is relieved
    uint32_t cores_ = 0;
    State state_ = State::Idle;
    int core_ = -1; // while running
    int claim_ = -1; // while ready: the core whose holder has to make room for it
    int64_t order_ = 0;
    bool arrived_ = false; // its host thread waits in acquire()
    std::atomic<bool> active_ = false;
    std::atomic<int> last_core_ = -1;
    Clock::time_point ready_since_{}; // while ready: since when it has no core
    Clock::time_point busy_since_{}; // when it came out of its last wait
    // when it looks again by itself; max: only when it is woken
    Clock::time_point wake_at_ = Clock::time_point::max();
    std::condition_variable cv_;
};

class Scheduler {
public:
    using StopFn = void (*)(void *cpu);

    explicit Scheduler(StopFn stop, Timing timing = {})
        : stop_(stop)
        , timing_(timing) {}

    // The thread was woken or started by somebody else: it takes its place among the ready ones (or a free core) now,
    // not when its host thread gets to run. Nothing happens when it has one already.
    void make_ready(Ticket &t, int priority, uint32_t cores) {
        if (cores == 0)
            return;
        const std::lock_guard<std::mutex> lock(mutex_);
        if (t.state_ != Ticket::State::Idle)
            return;
        enqueue_locked(t, priority, cores, Requeue::Back);
        dispatch_locked();
    }

    // Blocks until the thread owns one of `cores`; returns that core. Called by the thread itself.
    int acquire(Ticket &t, int priority, uint32_t cores, bool *waited = nullptr) {
        std::unique_lock<std::mutex> lock(mutex_);
        if (t.state_ == Ticket::State::Idle) {
            enqueue_locked(t, priority, cores, Requeue::Back);
            dispatch_locked();
        }
        t.arrived_ = true;
        if (waited)
            *waited = t.state_ == Ticket::State::Ready;
        while (t.state_ == Ticket::State::Ready) {
            const auto now = Clock::now();
            if (reclaim_host_work_locked(t.cores_, now)) {
                dispatch_locked(); // to the best waiter of that core, not necessarily this one
                continue;
            }
            if (end_reliefs_locked(now) || relieve_locked(t, now)) {
                dispatch_locked();
                continue;
            }
            t.wake_at_ = std::min({ press_claim_locked(t, now), host_work_deadline_locked(t.cores_), relief_deadline_locked(t, now) });
            if (t.wake_at_ == Clock::time_point::max())
                t.cv_.wait(lock);
            else
                t.cv_.wait_for(lock, t.wake_at_ - now);
        }
        t.arrived_ = false;
        // it may have been the one watching over a core that is in host work
        for (int c = 0; c < USER_CORES; c++) {
            if (cores_[c].thread && cores_[c].in_host_work)
                wake_best_locked(c, cores_[c].host_work_since + timing_.host_work_grace);
        }
        return t.core_;
    }

    // The thread blocks, ends or is parked: it gives up its core or its place among the ready ones.
    void release(Ticket &t) {
        if (!t.active())
            return;
        const std::lock_guard<std::mutex> lock(mutex_);
        if (leave_locked(t))
            dispatch_locked();
    }

    // Without a lock: does somebody want the core? The holder asks after every guest call.
    bool may_have_to_yield(int core) const {
        return wanted_[core].load(std::memory_order_relaxed);
    }

    // Called by the holder between guest runs. True when it had to give its core up: it is among the ready ones again
    // and has to call acquire().
    bool yield_if_wanted(Ticket &t) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (t.state_ != Ticket::State::Running || !wanted_[t.core_].load(std::memory_order_relaxed))
            return false;
        // moved by a new mask: like a thread that has just become ready there
        const Requeue where = cores_[t.core_].evicted ? Requeue::Back : Requeue::Front;
        const int priority = t.priority_;
        const uint32_t cores = t.cores_;
        const int rank = t.rank_;
        const Clock::time_point busy_since = t.busy_since_;
        leave_locked(t);
        enqueue_locked(t, priority, cores, where, rank);
        t.busy_since_ = busy_since; // it did not wait for anything
        dispatch_locked();
        return true;
    }

    // The priority or the mask of a thread has changed. Without a core of the game (cores == 0) it is not scheduled any
    // more. When it runs, the caller lets it notice: the thread itself with yield_if_wanted() at the end of its call.
    void update(Ticket &t, int priority, uint32_t cores) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (t.state_ == Ticket::State::Idle || (t.priority_ == priority && t.cores_ == cores))
            return;
        if (t.state_ == Ticket::State::Ready) {
            if (cores == 0) {
                // its host thread, if it waits already, must go on: it gets through without a core
                leave_locked(t);
                t.cv_.notify_one();
            } else {
                ready_.erase(std::find(ready_.begin(), ready_.end(), &t));
                t.state_ = Ticket::State::Idle;
                enqueue_locked(t, priority, cores, Requeue::Back);
            }
        } else if (cores == 0) {
            leave_locked(t);
        } else {
            t.priority_ = priority;
            t.rank_ = priority;
            t.cores_ = cores;
            Holder &h = cores_[t.core_];
            h.evicted = (cores & (1u << t.core_)) == 0;
            if (h.evicted)
                stop_(t.cpu);
        }
        dispatch_locked();
    }

    // The holder of a core starts host work that may block (file I/O). Most of it (a small read from the
    // page cache) is over sooner than a core changes hands, so the thread keeps the core at first; a ready
    // thread that finds the work older than host_work_grace takes the core over: the best one waiting
    // for this core is told to look again at that moment.
    void begin_host_work(Ticket &t) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (t.state_ != Ticket::State::Running)
            return;
        Holder &h = cores_[t.core_];
        h.in_host_work = true;
        h.host_work_since = Clock::now();
        wake_best_locked(t.core_, h.host_work_since + timing_.host_work_grace);
    }

    // False when the core was taken over meanwhile: the thread has to acquire one again.
    bool end_host_work(Ticket &t) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (t.state_ != Ticket::State::Running)
            return false;
        cores_[t.core_].in_host_work = false;
        return true;
    }

    // The thread is destroyed. True when it still held a core or a place among the ready ones.
    bool forget(Ticket &t) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (!leave_locked(t))
            return false;
        dispatch_locked();
        return true;
    }

    // Clears everything after all guest threads of a process were joined. Returns the number of
    // holders and waiters that were left over.
    int reset() {
        const std::lock_guard<std::mutex> lock(mutex_);
        int leaked = static_cast<int>(ready_.size());
        for (Holder &h : cores_) {
            if (!h.thread)
                continue;
            ++leaked;
            leave_locked(*h.thread);
        }
        std::erase_if(ready_, [](Ticket *t) {
            if (t->arrived_)
                return false; // still blocked here, a thread that is being torn down: it is let through below
            t->state_ = Ticket::State::Idle;
            t->active_.store(false, std::memory_order_release);
            return true;
        });
        dispatch_locked();
        return leaked;
    }

    int running() const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return static_cast<int>(std::count_if(cores_.begin(), cores_.end(), [](const Holder &h) { return h.thread != nullptr; }));
    }

    int waiting() const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return static_cast<int>(ready_.size());
    }

    const Ticket *holder(int core) const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return core >= 0 && core < USER_CORES ? cores_[core].thread : nullptr;
    }

#if !defined(NDEBUG) || ECV_ORACLE
    // For the list of what every thread waits for: visit(cpu, core or -1, priority, cores, its host thread waits for a core)
    template <typename Visit>
    void look(Visit &&visit) const {
        const std::lock_guard<std::mutex> lock(mutex_);
        for (int c = 0; c < USER_CORES; c++) {
            if (const Ticket *t = cores_[c].thread)
                visit(t->cpu, c, t->priority_, t->cores_, t->arrived_);
        }
        for (const Ticket *t : ready_)
            visit(t->cpu, -1, t->priority_, t->cores_, t->arrived_);
    }
#endif

private:
    struct Holder {
        Ticket *thread = nullptr;
        Clock::time_point since{};
        bool evicted = false; // its mask does not allow this core any more
        bool in_host_work = false;
        Clock::time_point host_work_since{};
        Clock::time_point relief_until = Clock::time_point::max(); // it has the core only for a moment
    };

    static bool ready_before(const Ticket *a, const Ticket *b) {
        return a->rank_ != b->rank_ ? a->rank_ < b->rank_ : a->order_ < b->order_;
    }

    void enqueue_locked(Ticket &t, int priority, uint32_t cores, Requeue where) {
        enqueue_locked(t, priority, cores, where, priority);
    }

    void enqueue_locked(Ticket &t, int priority, uint32_t cores, Requeue where, int rank) {
        t.priority_ = priority;
        t.rank_ = rank;
        t.ready_since_ = t.busy_since_ = Clock::now();
        t.cores_ = cores;
        t.order_ = where == Requeue::Front ? --front_seq_ : ++back_seq_;
        t.state_ = Ticket::State::Ready;
        t.claim_ = -1;
        t.wake_at_ = Clock::time_point::max();
        t.active_.store(true, std::memory_order_release);
        ready_.insert(std::upper_bound(ready_.begin(), ready_.end(), &t, ready_before), &t);
    }

    bool leave_locked(Ticket &t) {
        if (t.state_ == Ticket::State::Idle)
            return false;
        if (t.state_ == Ticket::State::Running)
            cores_[t.core_] = {};
        else
            ready_.erase(std::find(ready_.begin(), ready_.end(), &t));
        t.state_ = Ticket::State::Idle;
        t.core_ = -1;
        t.claim_ = -1;
        t.active_.store(false, std::memory_order_release);
        return true;
    }

    // Gives the free cores away and settles which holder has to make room for which ready thread.
    void dispatch_locked() {
        if (!ready_.empty()) {
            const auto now = Clock::now();
            for (auto it = ready_.begin(); it != ready_.end();) {
                Ticket &t = **it;
                const auto free_for_it = [&](int c) { return (t.cores_ & (1u << c)) && !cores_[c].thread; };
                int core = t.last_core_.load(std::memory_order_relaxed);
                if (core < 0 || !free_for_it(core)) {
                    core = -1;
                    for (int c = 0; c < USER_CORES && core < 0; c++) {
                        if (free_for_it(c))
                            core = c;
                    }
                }
                if (core < 0) {
                    ++it;
                    continue;
                }
                cores_[core] = { &t, now };
                if (t.rank_ != t.priority_) {
                    cores_[core].relief_until = now + timing_.relief;
                    wake_best_locked(core, cores_[core].relief_until);
                }
                t.state_ = Ticket::State::Running;
                t.core_ = core;
                t.last_core_.store(core, std::memory_order_relaxed);
                t.claim_ = -1;
                it = ready_.erase(it);
                if (t.arrived_)
                    t.cv_.notify_one(); // under the lock: the ticket may go away with its thread
            }
        }
        // Each ready thread claims at most one holder and each holder is claimed once, the best thread first.
        uint32_t claimed = 0;
        for (Ticket *t : ready_) {
            int victim = -1;
            for (int c = 0; c < USER_CORES; c++) {
                if (!(t->cores_ & (1u << c)) || (claimed & (1u << c)) || cores_[c].thread->rank_ <= t->rank_)
                    continue;
                if (victim < 0 || cores_[c].thread->rank_ >= cores_[victim].thread->rank_)
                    victim = c;
            }
            if (victim >= 0)
                claimed |= 1u << victim;
            if (t->claim_ != victim) {
                t->claim_ = victim;
                if (victim >= 0 && t->arrived_)
                    t->cv_.notify_one(); // it may sleep without a deadline
            }
        }
        for (int c = 0; c < USER_CORES; c++)
            wanted_[c].store((claimed & (1u << c)) != 0 || cores_[c].evicted, std::memory_order_relaxed);
    }

    // Lets the best thread waiting for `core` look at it again, unless it does so by `deadline` anyway.
    void wake_best_locked(int core, Clock::time_point deadline) {
        for (Ticket *t : ready_) {
            if (!(t->cores_ & (1u << core)) || !t->arrived_)
                continue;
            if (t->wake_at_ > deadline) {
                t->wake_at_ = deadline;
                t->cv_.notify_one();
            }
            return;
        }
    }

    // When the first of `cores` that is in host work may be taken over.
    Clock::time_point host_work_deadline_locked(uint32_t cores) const {
        auto deadline = Clock::time_point::max();
        for (int c = 0; c < USER_CORES; c++) {
            const Holder &h = cores_[c];
            if ((cores & (1u << c)) && h.thread && h.in_host_work)
                deadline = std::min(deadline, h.host_work_since + timing_.host_work_grace);
        }
        return deadline;
    }

    // Frees one of `cores` whose holder has been in blocking host work for longer than the grace period.
    bool reclaim_host_work_locked(uint32_t cores, Clock::time_point now) {
        for (int c = 0; c < USER_CORES; c++) {
            const Holder &h = cores_[c];
            if ((cores & (1u << c)) && h.thread && h.in_host_work && now - h.host_work_since >= timing_.host_work_grace)
                return leave_locked(*h.thread);
        }
        return false;
    }

    // The least important of the holders that keep the thread waiting without ever blocking themselves; -1: none.
    int hog_locked(const Ticket &t, Clock::time_point now) const {
        int hog = -1;
        for (int c = 0; c < USER_CORES; c++) {
            const Ticket *h = cores_[c].thread;
            if ((t.cores_ & (1u << c)) && h && h->rank_ <= t.rank_ && now - h->busy_since_ >= timing_.starved_after && (hog < 0 || h->rank_ >= cores_[hog].thread->rank_))
                hog = c;
        }
        return hog;
    }

    // A thread that has been starved goes before the least important of those for a moment.
    bool relieve_locked(Ticket &t, Clock::time_point now) {
        if (t.claim_ >= 0 || now - t.ready_since_ < timing_.starved_after)
            return false;
        const int hog = hog_locked(t, now);
        if (hog < 0)
            return false;
        ready_.erase(std::find(ready_.begin(), ready_.end(), &t));
        t.rank_ = cores_[hog].thread->rank_ - 1;
        ready_.insert(std::upper_bound(ready_.begin(), ready_.end(), &t, ready_before), &t);
        return true;
    }

    // The moment is over: from now on its own priority counts again.
    bool end_reliefs_locked(Clock::time_point now) {
        bool ended = false;
        for (Holder &h : cores_) {
            if (!h.thread || now < h.relief_until)
                continue;
            h.relief_until = Clock::time_point::max();
            h.thread->rank_ = h.thread->priority_;
            ended = true;
        }
        return ended;
    }

    // When a waiting thread has to look because of the two above.
    Clock::time_point relief_deadline_locked(const Ticket &t, Clock::time_point now) const {
        auto hogged = Clock::time_point::max();
        auto over = Clock::time_point::max();
        for (int c = 0; c < USER_CORES; c++) {
            const Holder &h = cores_[c];
            if (!(t.cores_ & (1u << c)) || !h.thread)
                continue;
            if (h.thread->rank_ <= t.rank_)
                hogged = std::min(hogged, h.thread->busy_since_ + timing_.starved_after);
            over = std::min(over, h.relief_until);
        }
        if (t.claim_ >= 0 || hogged == Clock::time_point::max())
            return over;
        // a holder that blocks before gives its core away and wakes somebody anyway
        return std::min(over, std::max({ hogged, t.ready_since_ + timing_.starved_after, now + timing_.recheck }));
    }

    // Stops the holder of the claimed core. A holder that woke this thread itself is at the end of a guest call and has
    // usually made room before; this is for the others. Returns when to look again; max when there is nobody to stop, a
    // freed core is handed over anyway.
    Clock::time_point press_claim_locked(const Ticket &t, Clock::time_point now) {
        if (t.claim_ < 0)
            return Clock::time_point::max();
        const Holder &h = cores_[t.claim_];
        if (now - h.since < timing_.min_slice)
            return h.since + timing_.min_slice;
        // again after a while: it may not have been in guest code when it was asked
        stop_(h.thread->cpu);
        return now + timing_.recheck;
    }

    StopFn stop_;
    Timing timing_;
    mutable std::mutex mutex_;
    std::array<Holder, USER_CORES> cores_{};
    std::vector<Ticket *> ready_; // best first
    int64_t back_seq_ = 0;
    int64_t front_seq_ = 0;
    // the holder of the core has to give it up
    std::array<std::atomic<bool>, USER_CORES> wanted_{};
};

} // namespace guest_sched
