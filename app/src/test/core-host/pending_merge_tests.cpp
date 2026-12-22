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

#include <renderer/pending_merge.h>

#include <gtest/gtest.h>

#include <atomic>
#include <set>
#include <stdexcept>
#include <thread>

using renderer::PendingMerge;
using Slots = std::vector<size_t>;

TEST(PendingMerge, ABusyCacheDefersWithoutBlockingAndTheNextRunMergesEverything) {
    PendingMerge pending;
    std::shared_mutex cache;
    int merges = 0;
    Slots merged;
    const auto merge = [&](const Slots &slots) { merges++, merged = slots; };

    EXPECT_TRUE(pending.run(cache, false, merge)); // nothing to do
    EXPECT_EQ(merges, 0);

    std::atomic<bool> compiling{ false }, stop{ false };
    std::thread compile([&] {
        std::shared_lock<std::shared_mutex> lock(cache);
        compiling = true;
        while (!stop)
            std::this_thread::yield();
    });
    while (!compiling)
        std::this_thread::yield();
    pending.add(3, 30);
    EXPECT_FALSE(pending.run(cache, false, merge));
    pending.add(1, 10);
    pending.add(3, 31);
    EXPECT_FALSE(pending.run(cache, false, merge));
    EXPECT_EQ(merges, 0);
    EXPECT_TRUE(pending.contains(30) && pending.contains(10) && pending.contains(31));
    EXPECT_FALSE(pending.contains(11));
    // an attempt that gave up leaves the cache open for other compiles
    EXPECT_TRUE(cache.try_lock_shared());
    cache.unlock_shared();

    stop = true;
    EXPECT_TRUE(pending.run(cache, true, merge)); // waits for the compile
    compile.join();
    EXPECT_EQ(merges, 1);
    EXPECT_EQ(merged, (Slots{ 1, 3 }));
    EXPECT_TRUE(pending.empty());
    EXPECT_FALSE(pending.contains(30));
}

TEST(PendingMerge, AFailedMergeStaysPendingAndReleasesTheCache) {
    PendingMerge pending;
    std::shared_mutex cache;
    pending.add(0, 5);
    EXPECT_THROW(pending.run(cache, false, [](const Slots &) { throw std::runtime_error("out of memory"); }), std::runtime_error);
    EXPECT_TRUE(pending.contains(5));
    EXPECT_TRUE(cache.try_lock());
    cache.unlock();
    EXPECT_TRUE(pending.run(cache, false, [](const Slots &slots) { EXPECT_EQ(slots, Slots{ 0 }); }));
    EXPECT_TRUE(pending.empty());
}

TEST(PendingMerge, NothingIsLostUnderConstantCompiles) {
    PendingMerge pending;
    std::shared_mutex cache;
    std::atomic<bool> stop{ false };
    std::vector<std::thread> compiles;
    for (int i = 0; i < 3; i++)
        compiles.emplace_back([&] {
            while (!stop)
                std::shared_lock<std::shared_mutex> lock(cache);
        });
    std::set<size_t> waiting, merged; // what a worker cache holds / what reached the main one
    const auto merge = [&](const Slots &slots) {
        for (const size_t slot : slots) {
            EXPECT_TRUE(waiting.contains(slot));
            merged.insert(slot);
            waiting.erase(slot);
        }
    };
    for (size_t key = 0; key < 2000; key++) {
        waiting.insert(key % 6);
        pending.add(key % 6, key);
        pending.run(cache, false, merge);
        EXPECT_EQ(pending.empty(), waiting.empty());
    }
    EXPECT_TRUE(pending.run(cache, true, merge));
    stop = true;
    for (auto &t : compiles)
        t.join();
    EXPECT_TRUE(waiting.empty());
    EXPECT_EQ(merged.size(), 6u);
}
