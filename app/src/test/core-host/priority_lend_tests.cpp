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

#include <renderer/priority_lend.h>

#include <gtest/gtest.h>

#include <map>

using renderer::PriorityLender;

namespace {
constexpr uint64_t render = 1, async_worker = 2, prewarm_a = 3, prewarm_b = 4;

struct Threads {
    std::map<uint64_t, int> nice{ { render, -4 }, { async_worker, 5 }, { prewarm_a, 10 }, { prewarm_b, 10 } };
    PriorityLender lender{
        [this](uint64_t t, int &n) {
            const auto it = nice.find(t);
            if (it == nice.end())
                return false; // the thread is gone
            n = it->second;
            return true;
        },
        [this](uint64_t t, int n) { nice[t] = n; }
    };
};
} // namespace

TEST(PriorityLend, TheWorkerGetsTheWaitersPriorityAndDropsBack) {
    Threads t;
    t.lender.block(render, prewarm_a);
    EXPECT_EQ(t.nice[prewarm_a], -4);
    EXPECT_EQ(t.nice[prewarm_b], 10);
    t.lender.unblock(render);
    t.lender.restore(prewarm_a, 10);
    EXPECT_EQ(t.nice[prewarm_a], 10);
}

TEST(PriorityLend, ALoanNeverLowersAPriority) {
    Threads t;
    t.lender.block(prewarm_a, async_worker); // a nice-10 waiter
    EXPECT_EQ(t.nice[async_worker], 5);
    t.lender.block(render, prewarm_b);
    t.lender.block(async_worker, prewarm_b); // a second, less urgent waiter
    EXPECT_EQ(t.nice[prewarm_b], -4);
    t.lender.block(prewarm_b, 0); // built by a thread that does not take loans
    EXPECT_EQ(t.nice, (std::map<uint64_t, int>{ { render, -4 }, { async_worker, 5 }, { prewarm_a, 10 }, { prewarm_b, -4 } }));
}

TEST(PriorityLend, ALoanReachesTheThreadTheWorkerItselfWaitsFor) {
    Threads t;
    // two prewarm jobs need the same shader: B builds it, A waits; then a draw needs A's pipeline
    t.lender.block(prewarm_a, prewarm_b);
    EXPECT_EQ(t.nice[prewarm_b], 10);
    t.lender.lend(render, prewarm_a);
    EXPECT_EQ(t.nice[prewarm_a], -4);
    EXPECT_EQ(t.nice[prewarm_b], -4);
    // once A has the shader, B is on its own again
    t.lender.unblock(prewarm_a);
    t.lender.restore(prewarm_b, 10);
    t.lender.lend(render, prewarm_a);
    EXPECT_EQ(t.nice[prewarm_b], 10);
}

TEST(PriorityLend, GoneThreadsAndCyclesAreHarmless) {
    Threads t;
    t.lender.block(render, 99);
    t.lender.lend(99, prewarm_a);
    EXPECT_EQ(t.nice[prewarm_a], 10);
    EXPECT_FALSE(t.nice.contains(99));
    t.lender.block(prewarm_a, prewarm_b);
    t.lender.block(prewarm_b, prewarm_a);
    t.lender.lend(render, prewarm_a);
    EXPECT_EQ(t.nice[prewarm_a], -4);
    EXPECT_EQ(t.nice[prewarm_b], -4);
}
