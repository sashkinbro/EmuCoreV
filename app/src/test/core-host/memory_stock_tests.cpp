// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/vulkan/memory_stock.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace {

using renderer::vulkan::memory_block_bytes;
using renderer::vulkan::MemoryKind;
using renderer::vulkan::MemoryStock;

constexpr uint64_t block = 32 * 1024 * 1024;

// Counts what the driver gave and has not got back
struct Driver {
    std::mutex mutex;
    std::set<int> out;
    int next = 1;
    std::atomic<int> given{ 0 };
    std::atomic<bool> empty{ false };

    bool take(int &memory) {
        if (empty)
            return false;
        const std::lock_guard lock(mutex);
        memory = next++;
        out.insert(memory);
        ++given;
        return true;
    }
    void give_back(const int memory) {
        const std::lock_guard lock(mutex);
        EXPECT_EQ(out.erase(memory), 1u);
    }
    size_t held() {
        const std::lock_guard lock(mutex);
        return out.size();
    }
};

void start(MemoryStock<int> &stock, Driver &driver) {
    stock.start(block, [&](const MemoryKind &, int &memory) { return driver.take(memory); }, [&](const int &memory) { driver.give_back(memory); });
}

template <typename F>
bool until(F &&f) {
    for (int i = 0; i < 2000; i++) {
        if (f())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

TEST(MemoryStock, HalfBlockPreparesTheFirstFullOne) {
    Driver driver;
    MemoryStock<int> stock;
    start(stock, driver);
    int memory = 0;
    EXPECT_FALSE(stock.pick({ 3, 0, block / 4 }, memory)); // too small to say anything
    EXPECT_FALSE(stock.pick({ 3, 0, block / 2 }, memory)); // the caller takes the half one itself
    ASSERT_TRUE(until([&] { return driver.given == 1; }));
    ASSERT_TRUE(until([&] { return stock.pick({ 3, 0, block }, memory); }));
    EXPECT_NE(memory, 0);
    EXPECT_TRUE(until([&] { return driver.given >= 2; })); // and the next one is on its way
    EXPECT_TRUE(stock.release(memory));
    stock.stop();
    EXPECT_EQ(driver.held(), 0u);
}

TEST(MemoryStock, KindsAreNotMixed) {
    Driver driver;
    MemoryStock<int> stock;
    start(stock, driver);
    int memory = 0;
    stock.pick({ 1, 0, block / 2 }, memory);
    ASSERT_TRUE(until([&] { return driver.given == 1; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_FALSE(stock.pick({ 1, 2, block }, memory));
    EXPECT_FALSE(stock.pick({ 2, 0, block }, memory));
    EXPECT_FALSE(stock.pick({ 1, 0, block + 1 }, memory));
    EXPECT_TRUE(stock.pick({ 1, 0, block }, memory));
}

TEST(MemoryStock, OnlyFullBlocksAreReleasedByTheHelper) {
    Driver driver;
    MemoryStock<int> stock;
    start(stock, driver);
    int own = 0, small = 0;
    ASSERT_TRUE(driver.take(own));
    ASSERT_TRUE(driver.take(small));
    stock.taken({ 0, 0, block }, own);
    stock.taken({ 0, 0, block / 8 }, small);
    EXPECT_FALSE(stock.release(small));
    driver.give_back(small);
    EXPECT_TRUE(stock.release(own));
    EXPECT_FALSE(stock.release(own)); // once
    EXPECT_TRUE(until([&] { return driver.held() == 0; }));
}

TEST(MemoryStock, NoMemoryIsNotAskedForAgainAndAgain) {
    Driver driver;
    std::atomic<int> asked{ 0 };
    MemoryStock<int> stock;
    stock.start(block, [&](const MemoryKind &, int &) { ++asked; return false; }, [&](const int &memory) { driver.give_back(memory); });
    int memory = 0;
    EXPECT_FALSE(stock.pick({ 0, 0, block }, memory));
    ASSERT_TRUE(until([&] { return asked == 1; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    EXPECT_EQ(asked, 1);
    EXPECT_FALSE(stock.pick({ 0, 0, block }, memory));
    EXPECT_TRUE(until([&] { return asked == 2; }));
}

TEST(MemoryStock, AfterTheStopTheCallerDoesItItself) {
    Driver driver;
    MemoryStock<int> stock;
    start(stock, driver);
    int memory = 0;
    ASSERT_TRUE(driver.take(memory));
    stock.taken({ 0, 0, block }, memory);
    stock.stop();
    int other = 0;
    EXPECT_FALSE(stock.pick({ 0, 0, block }, other));
    EXPECT_FALSE(stock.release(memory));
    driver.give_back(memory);
    EXPECT_EQ(driver.held(), 0u);
}

TEST(MemoryStock, ManyThreadsLoseNothing) {
    Driver driver;
    MemoryStock<int> stock;
    start(stock, driver);
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; t++) {
        threads.emplace_back([&, t] {
            const MemoryKind kind{ static_cast<uint32_t>(t % 2), 0, block };
            std::vector<int> mine;
            for (int i = 0; i < 400; i++) {
                int memory = 0;
                if (!stock.pick(kind, memory)) {
                    ASSERT_TRUE(driver.take(memory));
                    stock.taken(kind, memory);
                }
                mine.push_back(memory);
                if (i % 3 != 0) {
                    ASSERT_TRUE(stock.release(mine.front()));
                    mine.erase(mine.begin());
                }
            }
            for (const int memory : mine)
                ASSERT_TRUE(stock.release(memory));
        });
    }
    for (std::thread &thread : threads)
        thread.join();
    stock.stop();
    EXPECT_EQ(driver.held(), 0u);
}

TEST(MemoryStock, BlocksGrowWithTheResolution) {
    EXPECT_EQ(memory_block_bytes(0.5f), block);
    EXPECT_EQ(memory_block_bytes(1.0f), block);
    EXPECT_EQ(memory_block_bytes(1.5f), block * 2);
    EXPECT_EQ(memory_block_bytes(3.0f), block * 4);
}

} // namespace
