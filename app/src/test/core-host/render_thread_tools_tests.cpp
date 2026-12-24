// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/command_ring.h>
#include <threads/recycler.h>
#include <vkutil/few.h>

#include <gtest/gtest.h>

#include <atomic>
#include <numeric>
#include <set>
#include <thread>

TEST(Recycler, NobodyEverGetsAUsedOne) {
    struct Pool {
        int id = 0;
        bool used = false;
    };
    std::atomic<int> cleaned{ 0 };
    Recycler<Pool> recycler;
    recycler.start([&](Pool &pool) { pool.used = false; cleaned++; }, { Pool{ 3, false } });
    std::vector<Pool> frames{ { 0 }, { 1 }, { 2 } };
    for (int i = 0; i < 20000; i++) {
        Pool &frame = frames[i % 3];
        frame.used = true;
        frame = recycler.exchange(frame);
        ASSERT_FALSE(frame.used);
        ASSERT_EQ(std::set<int>({ frames[0].id, frames[1].id, frames[2].id }).size(), 3u);
    }
    const std::vector<Pool> left = recycler.stop();
    ASSERT_EQ(left.size(), 1u);
    EXPECT_EQ(left[0].id + frames[0].id + frames[1].id + frames[2].id, 6);
    EXPECT_GE(cleaned.load(), 19999);
    // without the thread the caller cleans it
    frames[0].used = true;
    EXPECT_FALSE(recycler.exchange(frames[0]).used);
}

TEST(CommandRing, HandsOutEachOnlyOnceUntilItComesBack) {
    renderer::CommandRing ring;
    std::set<renderer::Command *> all;
    for (size_t i = 0; i < renderer::CommandRing::capacity; i++) {
        renderer::Command *const command = ring.allocate();
        ASSERT_NE(command, nullptr);
        ASSERT_EQ(reinterpret_cast<uintptr_t>(command) % 64, 0u);
        ASSERT_TRUE(all.insert(command).second);
    }
    EXPECT_EQ(ring.allocate(), nullptr);
    ring.release();
    EXPECT_EQ(all.count(ring.allocate()), 1u);
    EXPECT_EQ(ring.allocate(), nullptr);
}

TEST(CommandRing, TwoThreads) {
    renderer::CommandRing ring;
    constexpr uint64_t total = 1'000'000;
    std::atomic<renderer::Command *> list{ nullptr };
    renderer::Command head;
    std::atomic<uint64_t> recorded{ 0 };
    std::vector<renderer::Command *> order(total);
    std::thread guest([&] {
        for (uint64_t i = 0; i < total; i++) {
            renderer::Command *command;
            while (!(command = ring.allocate()))
                std::this_thread::yield();
            EXPECT_EQ(command->flags, 0);
            command->completion_id = i;
            order[i] = command;
            recorded.store(i + 1, std::memory_order_release);
        }
    });
    uint64_t wrong = 0;
    for (uint64_t i = 0; i < total; i++) {
        while (recorded.load(std::memory_order_acquire) <= i)
            std::this_thread::yield();
        wrong += order[i]->completion_id != i;
        ring.release();
    }
    guest.join();
    EXPECT_EQ(wrong, 0u);
}

TEST(Few, KeepsAllOfThemInOrder) {
    vkutil::Few<int, 4> list;
    for (int round = 0; round < 3; round++) {
        EXPECT_TRUE(list.empty());
        const int count = round == 1 ? 3 : 11;
        for (int i = 0; i < count; i++) {
            list.push_back(i);
            ASSERT_EQ(list.size(), static_cast<size_t>(i + 1));
            for (int k = 0; k <= i; k++)
                ASSERT_EQ(list[k], k);
        }
        EXPECT_EQ(std::accumulate(list.begin(), list.end(), 0), count * (count - 1) / 2);
        list.clear();
    }
}
