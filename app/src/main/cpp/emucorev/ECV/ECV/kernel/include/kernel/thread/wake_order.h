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

// A thread that wakes another one goes on.
// On the console it keeps its core, so the next few instructions of the game are over long before the woken thread has done its work.
// Here the system may put the woken thread on the very processor its waker runs on: the waker then stands between two instructions for
// milliseconds (22 of 24 such pauses in 15 seconds of Sly 2), and short work is done before it goes on. Sly 2 starts the drawing of a frame
// and only then clears the flag that says "drawn": the flag of a frame that was drawn meanwhile was lost, and the game stood still for good.
// So a thread that was woken looks after its waker, before its first instruction and at its later calls: when that one has not gone on and
// has no processor either, it gives way for a moment.
//
// And the other way round: a thread the game has started on a piece of work has a core of its own there and works from the first moment on.
// Here it may stand in a queue for a processor, or sit on one that is three times slower. The thread that draws in Sly 2 gives a part of the
// frame to a helper, draws the rest, turns to the matrices of the next frame and only then waits for the helper: one that was late drew the
// end of its part with the camera of the next frame (the picture blinked when the camera turned). So before a thread tells the others that
// something is done, it lets its helpers that want a processor come level with its own work.
// Level is not enough for one it is going to wait for: a processor may run at a third of its speed, and nobody tells. Such a one may take
// twice the time.
// And a thread says "done" many times in a frame, mostly long before it waits for its helper: what it may spend on stepping aside would be
// gone when it matters. So it remembers which of these calls was the last one before the wait. There the helper may finish, whatever it takes:
// that costs nothing, its starter would stand and wait for it a moment later.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#ifdef __linux__
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <sched.h>
#include <unistd.h>
#endif

namespace wake_order {

using Clock = std::chrono::steady_clock;
using std::chrono::microseconds;

// What the others see of a thread that runs code of the game.
struct Progress {
    std::atomic<uint32_t> steps = 0;
    std::atomic<int32_t> clock = 0; // of the time it has spent on a processor; 0: there is none
    std::atomic<uint32_t> stretch = 0; // another number: it has waited, for somebody or for a core of the console
    std::atomic<uint32_t> new_code = 0; // one more as the code it has come to is translated and one more when that is over

    // By the thread itself: a call of the game is over.
    void call_done() { advance(1); }
    // By the thread itself: it waits or gives its core of the console away. What it does next may take any time there as well.
    void leaves_core() {
        advance(ENOUGH);
        begins_anew();
    }
    // By the thread itself: it had to wait for a core as it would have on the console.
    void begins_anew() { stretch.store(stretch.load(std::memory_order_relaxed) + 1, std::memory_order_release); }

    // The call that woke somebody and the one after it.
    static constexpr uint32_t ENOUGH = 2;

private:
    void advance(uint32_t n) { steps.store(steps.load(std::memory_order_relaxed) + n, std::memory_order_release); }
};

// How far a processor comes in the same time, compared with the fastest one; 1024: as far as that.
constexpr int FULL_SPEED = 1024;

struct Place {
    int processor = -1;
    bool wants_it = false; // it runs or would like to; false: it sleeps
};

// From a line of /proc/<process>/task/<thread>/stat. The name may hold anything, brackets included.
inline Place place_from(const char *stat) {
    Place place;
#ifdef __linux__
    const char *at = std::strrchr(stat, ')');
    if (!at || at[1] != ' ' || !at[2])
        return place;
    at += 2;
    const bool wants_it = *at == 'R'; // field 3
    for (int field = 3; field < 39; field++) {
        at = std::strchr(at, ' ');
        if (!at)
            return place;
        ++at;
    }
    place.processor = std::atoi(at);
    place.wants_it = wants_it;
#else
    (void)stat;
#endif
    return place;
}

// The thread whose call has made something ready that nobody waited for. Who takes it later has been woken by that thread all the same:
// it was only still busy. Kept with the object, under its lock.
struct Giver {
    std::shared_ptr<Progress> by; // mostly it is the same one
    uint32_t steps = 0;

    void is(const std::shared_ptr<Progress> &giver) {
        if (by != giver)
            by = giver;
        if (giver)
            steps = giver->steps.load(std::memory_order_relaxed);
    }
};

struct System {
    static Clock::time_point now() { return Clock::now(); }
    static void sleep(microseconds time) { std::this_thread::sleep_for(time); }
#ifdef __linux__
    // of the calling thread (the kernel's own number of it: nobody has to ask a thread that may be gone)
    static int32_t own_clock() { return static_cast<int32_t>((~static_cast<uint32_t>(gettid()) << 3) | 6); }
    // Nanoseconds on a processor, up to this moment when it runs; negative: the thread is gone.
    static int64_t processor_time(int32_t clock) {
        timespec t{};
        return clock_gettime(static_cast<clockid_t>(clock), &t) == 0 ? t.tv_sec * INT64_C(1000000000) + t.tv_nsec : -1;
    }
    static Place place(int32_t clock) {
        char text[512];
        std::snprintf(text, sizeof(text), "/proc/self/task/%d/stat", static_cast<int>(~(clock >> 3)));
        const int file = open(text, O_RDONLY | O_CLOEXEC);
        if (file < 0)
            return {};
        const ssize_t size = read(file, text, sizeof(text) - 1);
        close(file);
        text[std::max<ssize_t>(size, 0)] = 0;
        return place_from(text);
    }
    static int own_processor() { return sched_getcpu(); }
    // empty: they are all alike, or nobody knows
    static const std::vector<int> &speeds() {
        static const std::vector<int> all = [] {
            std::vector<int> found;
            for (unsigned i = 0; i < std::min(std::thread::hardware_concurrency(), 64u); i++) {
                char name[80];
                std::snprintf(name, sizeof(name), "/sys/devices/system/cpu/cpu%u/cpu_capacity", i);
                int speed = 0;
                if (std::FILE *const file = std::fopen(name, "re")) {
                    if (std::fscanf(file, "%d", &speed) != 1)
                        speed = 0;
                    std::fclose(file);
                }
                if (speed <= 0)
                    return std::vector<int>();
                found.push_back(std::min(speed, FULL_SPEED));
            }
            return found;
        }();
        return all;
    }
#else
    static int32_t own_clock() { return 0; }
    static int64_t processor_time(int32_t) { return -1; }
    static Place place(int32_t) { return {}; }
    static int own_processor() { return -1; }
    static const std::vector<int> &speeds() {
        static const std::vector<int> none;
        return none;
    }
#endif
};

// Belongs to the woken thread.
template <typename Host = System>
class Waker {
public:
    static constexpr microseconds PAUSE{ 50 }; // one step aside
    static constexpr microseconds AGAIN{ 200 }; // between two looks at a waker that runs
    static constexpr microseconds MOST{ 4000 }; // what one wake may cost at all ...
    static constexpr int IN_THE_QUEUE = 15; // ... so many times over while the waker stands in the queue for a processor
    static constexpr int64_t WENT_ON_NS = 300000; // so long on a processor: it is past its next instructions, whatever they are

    // By the waker, while this thread waits and with its lock held.
    void note(const std::shared_ptr<Progress> &waker) { note(waker, waker->steps.load(std::memory_order_relaxed)); }

    // By this thread (`self`), as it takes what `giver` has made ready. With the lock of the object held.
    void takes_from(const Giver &giver, const std::shared_ptr<Progress> &self) {
        if (giver.by && giver.by != self && giver.by->steps.load(std::memory_order_acquire) - giver.steps < Progress::ENOUGH)
            note(giver.by, giver.steps);
    }

private:
    void note(const std::shared_ptr<Progress> &waker, uint32_t steps) {
        seen = steps;
        if (by != waker)
            by = waker;
        pending = true;
        first_time = -1;
        left = MOST;
        again = IN_THE_QUEUE;
        look_at = {};
    }

public:
    // By the woken thread, before code of the game and before each of its calls.
    void look() {
        if (pending)
            look_now();
    }

    bool waits_for_it() const { return pending; }

#if ECV_ORACLE
    static inline std::atomic<uint32_t> steps_aside = 0; // lab: of all threads
    static inline std::atomic<uint32_t> ends[4] = {}; // it went on although the waker had not been seen to: gone, long enough on a processor, runs, too late
    static void given_up(int why) { ends[why].fetch_add(1, std::memory_order_relaxed); }
#else
    static void given_up(int) {}
#endif

private:
    void look_now() {
        for (;;) {
            if (by->steps.load(std::memory_order_acquire) - seen >= Progress::ENOUGH)
                break;
            const auto now = Host::now();
            if (now < look_at)
                return;
            const int32_t clock = by->clock.load(std::memory_order_relaxed);
            const int64_t a = clock ? Host::processor_time(clock) : -1;
            if (a < 0) {
                given_up(0);
                break;
            }
            // what the JIT needs for code that is new is no way of the thread: it stands where it stood
            const uint32_t new_code = by->new_code.load(std::memory_order_acquire);
            if (first_time < 0 || new_code != seen_code || new_code % 2) {
                first_time = a;
                seen_code = new_code;
            }
            if (a - first_time >= WENT_ON_NS) {
                given_up(1);
                break;
            }
            if (Host::processor_time(clock) != a || Host::processor_time(clock) != a) { // its time goes on: it runs
                look_at = now + AGAIN;
                given_up(2);
                return;
            }
            if (left <= microseconds::zero()) {
                // it may wait for something of ours nobody knows of; but one that only gets no processor still stands before its next instruction
                if (again <= 0 || !Host::place(clock).wants_it) {
                    given_up(3);
                    break;
                }
                --again;
                left = MOST;
            }
            Host::sleep(PAUSE);
#if ECV_ORACLE
            steps_aside.fetch_add(1, std::memory_order_relaxed);
#endif
            left -= std::max(PAUSE, std::chrono::duration_cast<microseconds>(Host::now() - now));
        }
        pending = false;
    }

    std::shared_ptr<Progress> by; // kept for the next wake, mostly it is the same one
    uint32_t seen = 0, seen_code = 0;
    bool pending = false;
    int64_t first_time = -1;
    microseconds left{ 0 };
    int again = 0;
    Clock::time_point look_at{};
};

// The calls with which a thread of the game tells others that something is done.
constexpr bool says_done(uint32_t nid) {
    switch (nid) {
    case 0xE6B761D1: // sceKernelSignalSema
    case 0xEC94DFF7: // sceKernelSetEventFlag
    case 0x324218CD: // sceKernelSetEvent
    case 0x8D27BAD6: // sceKernelPulseEvent
    case 0xD4C367B2: // sceKernelSendSignal
    case 0x6ED2E2DC: // sceKernelSignalCond
    case 0xC2E7AC22: // sceKernelSignalCondAll
    case 0x1269F4EC: // sceKernelSignalCondTo
    case 0x3AC63B9A: // sceKernelSignalLwCond
    case 0xE5241A0C: // sceKernelSignalLwCondAll
    case 0xFC1A48EB: // sceKernelSignalLwCondTo
    case 0x0CA71EA2: // sceKernelSendMsgPipe
    case 0xDFC670E0: // sceKernelTrySendMsgPipe
        return true;
    default:
        return false;
    }
}

// Belongs to the thread that starts others on their work.
template <typename Host = System>
class Helpers {
public:
    static constexpr microseconds BEHIND{ 300 }; // so far apart they may be
    static constexpr microseconds PAUSE{ 50 }; // one step aside
    static constexpr microseconds MOST{ 4000 }; // what all the steps may cost at once ...
    static constexpr int SHARE = 16; // ... and one part in so many of the time that passes
    static constexpr microseconds OLD{ 100000 }; // work that takes longer is not a part of this frame
    static constexpr microseconds LAST_MOST{ 8000 }; // at the last call before the owner waits for it
    static constexpr int64_t SOON_NS = 1000000; // so little work of the owner is between that call and the wait
    static constexpr uint8_t NOT_FOR = 60; // so many times it is left alone after it did not finish there

    // By the owner (`self`) as it wakes or starts `helper`, which has not gone on yet.
    void note(const Progress &self, const std::shared_ptr<Progress> &helper) {
        Entry *entry = &entries[0];
        for (Entry &e : entries) {
            if (e.who == helper) {
                entry = &e;
                break;
            }
            if (e.active < entry->active || (e.active == entry->active && e.since < entry->since))
                entry = &e;
        }
        count -= entry->active;
        entry->active = false;
        const int32_t own = self.clock.load(std::memory_order_relaxed), its = helper->clock.load(std::memory_order_relaxed);
        if (!own || !its)
            return; // new: nobody has seen it run
        entry->its_time = Host::processor_time(its);
        entry->own_time = Host::processor_time(own);
        if (entry->its_time < 0 || entry->own_time < 0)
            return;
        if (entry->calls && entry->calls >= entry->last_call && !(entry->joins & 1))
            entry->last_call = 0; // it has not waited for it this time
        if (entry->who != helper) {
            entry->who = helper;
            entry->joins = 0;
            entry->last_call = 0;
            entry->not_for = 0;
        }
        entry->calls = 0;
        if (entry->not_for)
            --entry->not_for;
        entry->joins = static_cast<uint8_t>(entry->joins << 1);
        entry->stretch = helper->stretch.load(std::memory_order_acquire);
        entry->since = Host::now();
        entry->active = true;
        ++count;
    }

    // A wait of the owner (`self`) is over because of what `who` has done. By the owner, or while it waits and with its lock held.
    void waited_for(const std::shared_ptr<Progress> &who, const Progress &self) {
        for (Entry &e : entries) {
            if (e.who != who)
                continue;
            if (!(e.joins & 1) && e.calls) {
                const bool soon = Host::processor_time(self.clock.load(std::memory_order_relaxed)) - e.own_at_call < SOON_NS;
                if (e.last_call != e.calls || !soon)
                    e.last_call = soon && !e.not_for ? e.calls : 0;
            }
            e.joins |= 1;
        }
    }

    // Does it still look after somebody?
    bool any() const { return count != 0; }

    // By the owner, before it says that something is done.
    void catch_up(const Progress &self) {
        auto begin = Host::now();
        left = std::min<Clock::duration>(MOST, left + (begin - last) / SHARE);
        last = begin;
        bool costs = false;
        for (Entry &e : entries) {
            if (!e.active)
                continue;
            if (e.calls < UINT8_MAX)
                ++e.calls;
            if (e.calls == e.last_call && e.who->stretch.load(std::memory_order_acquire) == e.stretch)
                begin += finishes(e); // that is not a part of what it may spend
            bool aside = false;
            while (e.active && goes_on(self, e, costs)) {
                aside = true;
                Host::sleep(PAUSE);
#if ECV_ORACLE
                steps_aside.fetch_add(1, std::memory_order_relaxed);
#endif
            }
            if (aside && !e.active)
                ended(0);
            if (e.active || e.calls == e.last_call)
                e.own_at_call = Host::processor_time(self.clock.load(std::memory_order_relaxed));
            else
                e.calls = 0; // it was ready in time: that tells nothing about the last call
        }
        if (costs) {
            last = Host::now();
            left -= last - begin;
        }
    }

#if ECV_ORACLE
    static inline std::atomic<uint32_t> steps_aside = 0, steps_last = 0; // lab: of all threads; the second one at the last call before a wait
    static inline std::atomic<uint32_t> ends[3] = {}; // the owner steps aside no longer: the helper is done, no time left for it, it has had enough
    static void ended(int why) { ends[why].fetch_add(1, std::memory_order_relaxed); }
#else
    static void ended(int) {}
#endif

private:
    struct Entry {
        std::shared_ptr<Progress> who; // kept for the next time, mostly it is the same one
        bool active = false;
        uint8_t joins = 0; // a bit for each of the last times it was woken: has the owner waited for it then; the lowest one is this time
        uint8_t calls = 0; // with which the owner has said "done" since it was woken
        uint8_t last_call = 0; // the one after which the owner waited for it last time; 0: nobody knows
        uint8_t not_for = 0;
        uint32_t stretch = 0;
        int64_t its_time = 0, own_time = 0; // on a processor, as it was woken
        int64_t own_at_call = 0;
        Clock::time_point since{};
    };

    static int64_t speed(int processor) {
        const auto &all = Host::speeds();
        return processor >= 0 && static_cast<size_t>(processor) < all.size() ? all[processor] : FULL_SPEED;
    }

    // The next thing the owner does is to wait for it.
    Clock::duration finishes(Entry &e) {
        const auto begin = Host::now();
        while (e.who->stretch.load(std::memory_order_acquire) == e.stretch) {
            if (Host::now() - begin >= LAST_MOST) { // it does not get ready, or it waits for the owner in a way nobody sees
                e.last_call = 0;
                e.not_for = NOT_FOR;
                break;
            }
            Host::sleep(PAUSE);
#if ECV_ORACLE
            steps_last.fetch_add(1, std::memory_order_relaxed);
#endif
        }
        const Clock::duration took = Host::now() - begin;
        last += took;
        return took;
    }

    // Is it so far behind that the owner steps aside (once more)?
    bool goes_on(const Progress &self, Entry &e, bool &costs) {
        const auto forget = [&] {
            e.active = false;
            --count;
            return false;
        };
        if (e.who->stretch.load(std::memory_order_acquire) != e.stretch)
            return forget(); // the work is done, or it waits for something itself
        const auto now = Host::now();
        if (now - e.since < BEHIND)
            return false;
        if (now - e.since > OLD)
            return forget();
        const int64_t its = Host::processor_time(e.who->clock.load(std::memory_order_relaxed)) - e.its_time;
        const int64_t own = Host::processor_time(self.clock.load(std::memory_order_relaxed)) - e.own_time;
        if (its < 0 || own < 0)
            return forget();
        constexpr int64_t behind = std::chrono::nanoseconds(BEHIND).count();
        const bool awaited = e.joins & 0b11110;
        if (awaited && its < 2 * own && Clock::duration(now - last) < left) {
            costs = true;
            return true;
        }
        if (awaited)
            ended(its < 2 * own ? 1 : 2);
        const auto &all = Host::speeds();
        const int64_t slowest = all.empty() ? FULL_SPEED : *std::min_element(all.begin(), all.end());
        if (own - its * slowest / FULL_SPEED <= behind)
            return false; // wherever they run
        if (Clock::duration(now - last) >= left)
            return false; // not today
        costs = true;
        const Place place = Host::place(e.who->clock.load(std::memory_order_relaxed));
        return place.wants_it && own * speed(Host::own_processor()) / FULL_SPEED - its * speed(place.processor) / FULL_SPEED > behind;
    }

    std::array<Entry, 4> entries;
    int count = 0;
    Clock::duration left = MOST;
    Clock::time_point last{};
};

} // namespace wake_order
