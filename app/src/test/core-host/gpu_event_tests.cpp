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

// The GPU driver event behind sceGxmWaitEvent (renderer/gpu_event.h): a call blocks until the next event, returns at once for
// an event it has not seen, and never waits longer than its timeout.
#include <renderer/gpu_event.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

namespace {

using namespace std::chrono_literals;

bool wait_for(renderer::GpuEventGate &gate, uint64_t &seen, const std::chrono::microseconds timeout, const std::atomic<bool> *abort = nullptr, int *blocked = nullptr) {
    return gate.wait(
        seen, timeout, [&] { return abort && abort->load(); }, [&] {
            if (blocked)
                ++*blocked;
        });
}

TEST(GpuEvent, WaitsForTheNextEventAndReturnsOnSignal) {
    renderer::GpuEventGate gate;
    uint64_t seen = gate.generation();
    std::atomic<bool> woke{ false };
    std::thread waiter([&] {
        EXPECT_TRUE(wait_for(gate, seen, 5s));
        woke = true;
    });
    std::this_thread::sleep_for(50ms);
    EXPECT_FALSE(woke.load());
    gate.signal();
    waiter.join();
    EXPECT_TRUE(woke.load());
}

TEST(GpuEvent, AnEventNotSeenYetIsPendingAndDoesNotBlock) {
    renderer::GpuEventGate gate;
    uint64_t seen = gate.generation();
    gate.signal();
    int blocked = 0;
    EXPECT_TRUE(wait_for(gate, seen, 5s, nullptr, &blocked));
    EXPECT_EQ(blocked, 0);
    // consumed: the next call has to wait again
    EXPECT_FALSE(wait_for(gate, seen, 20ms, nullptr, &blocked));
    EXPECT_EQ(blocked, 1);
}

TEST(GpuEvent, TimesOutWithoutAnEvent) {
    renderer::GpuEventGate gate;
    uint64_t seen = gate.generation();
    const auto begin = std::chrono::steady_clock::now();
    EXPECT_FALSE(wait_for(gate, seen, 30ms));
    EXPECT_GE(std::chrono::steady_clock::now() - begin, 25ms);
}

TEST(GpuEvent, AbortEndsTheWaitEarly) {
    renderer::GpuEventGate gate;
    uint64_t seen = gate.generation();
    std::atomic<bool> abort{ false };
    std::thread waiter([&] {
        const auto begin = std::chrono::steady_clock::now();
        wait_for(gate, seen, 10s, &abort); // an abort that comes with a wake-up counts as an event; the call only has to return
        EXPECT_LT(std::chrono::steady_clock::now() - begin, 5s);
    });
    std::this_thread::sleep_for(30ms);
    abort = true;
    gate.signal(); // the renderer wakes every waiter when it aborts
    waiter.join();

    // without any wake-up the abort flag alone is picked up at the timeout at the latest
    uint64_t seen_again = gate.generation();
    const auto begin = std::chrono::steady_clock::now();
    EXPECT_FALSE(wait_for(gate, seen_again, 40ms, &abort));
    EXPECT_LT(std::chrono::steady_clock::now() - begin, 5s);
}

TEST(GpuEvent, EveryWaiterSeesAnEvent) {
    renderer::GpuEventGate gate;
    std::atomic<int> woken{ 0 };
    std::thread waiters[3];
    uint64_t seen[3];
    for (auto &s : seen)
        s = gate.generation();
    for (int i = 0; i < 3; i++)
        waiters[i] = std::thread([&, i] {
            if (wait_for(gate, seen[i], 5s))
                ++woken;
        });
    std::this_thread::sleep_for(50ms);
    gate.signal();
    for (auto &t : waiters)
        t.join();
    EXPECT_EQ(woken.load(), 3);
}

} // namespace
