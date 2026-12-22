// EmuCoreV project / Copyright (C) 2026 EmuCoreV team
#include <dynarmic/interface/versioned_monitor.h>
#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

using Dynarmic::VersionedMonitor;

namespace {
struct Memory {
    VersionedMonitor monitor{ 16 };
    alignas(64) std::atomic<uint32_t> words[64]{};

    uint32_t load(size_t cpu, uint32_t index) {
        return monitor.ReadAndMark<uint32_t>(cpu, address(index), [&] { return words[index].load(std::memory_order_relaxed); });
    }
    bool store(size_t cpu, uint32_t index, uint32_t value) {
        return monitor.DoExclusiveOperation<uint32_t>(cpu, address(index), [&](uint32_t expected) { return words[index].compare_exchange_strong(expected, value); });
    }
    static uint64_t address(uint32_t index) { return 0x81000000 + index * 4; }
};
} // namespace

TEST(VersionedMonitor, AStoreNeedsItsOwnReservationOnce) {
    Memory m;
    EXPECT_FALSE(m.store(0, 0, 1));
    EXPECT_EQ(m.load(0, 0), 0u);
    EXPECT_TRUE(m.store(0, 0, 1));
    EXPECT_FALSE(m.store(0, 0, 2)); // used up
    m.load(0, 0);
    EXPECT_FALSE(m.store(0, 8, 2)); // another address, and the reservation is gone
    EXPECT_FALSE(m.store(0, 0, 2));
    m.load(0, 0);
    m.monitor.ClearProcessor(0);
    EXPECT_FALSE(m.store(0, 0, 2));
    m.load(0, 0);
    m.monitor.Clear();
    EXPECT_FALSE(m.store(0, 0, 2));
    EXPECT_EQ(m.words[0].load(), 1u);
}

TEST(VersionedMonitor, AnotherStoreEndsTheReservationEvenWithTheSameValue) {
    Memory m;
    m.load(0, 4);
    m.load(1, 4);
    EXPECT_TRUE(m.store(1, 4, 7));
    m.load(1, 4);
    EXPECT_TRUE(m.store(1, 4, 0)); // the old value is back
    EXPECT_FALSE(m.store(0, 4, 9));
    EXPECT_EQ(m.words[4].load(), 0u);
}

TEST(VersionedMonitor, OtherLoadsAndFailedStoresKeepTheReservation) {
    Memory m;
    m.load(0, 4);
    m.load(1, 4);
    m.load(2, 4);
    m.words[4] = 5; // an ordinary store: found by the value
    EXPECT_FALSE(m.store(1, 4, 6));
    m.words[4] = 0;
    EXPECT_TRUE(m.store(2, 4, 8));
    EXPECT_FALSE(m.store(0, 4, 9));
}

TEST(VersionedMonitor, CountersOfManyThreadsLoseNothing) {
    Memory m;
    constexpr int threads = 6, rounds = 20000;
    std::vector<std::thread> workers;
    for (int cpu = 0; cpu < threads; cpu++)
        workers.emplace_back([&, cpu] {
            for (int i = 0; i < rounds; i++) {
                const uint32_t index = (i % 3) * 16;
                uint32_t value;
                do
                    value = m.load(cpu, index);
                while (!m.store(cpu, index, value + 1));
            }
        });
    for (auto &w : workers)
        w.join();
    EXPECT_EQ(m.words[0] + m.words[16] + m.words[32], uint32_t(threads * rounds));
}

// A free list without tags: right only when a store fails after "taken and put back".
TEST(VersionedMonitor, AFreeListWithoutTagsStaysWhole) {
    Memory m;
    constexpr uint32_t nodes = 8, head = 32; // word n = next of node n, 0 = end
    for (uint32_t n = 1; n <= nodes; n++)
        m.words[n] = n == nodes ? 0 : n + 1;
    m.words[head] = 1;
    std::atomic<uint32_t> owned[nodes + 1]{};
    std::atomic<int> errors = 0;
    std::vector<std::thread> workers;
    for (int cpu = 0; cpu < 6; cpu++)
        workers.emplace_back([&, cpu] {
            for (int i = 0; i < 30000; i++) {
                uint32_t node;
                do {
                    node = m.load(cpu, head);
                    if (!node)
                        break;
                } while (!m.store(cpu, head, m.words[node].load()));
                if (!node)
                    continue;
                errors += owned[node].exchange(1) != 0;
                owned[node] = 0;
                uint32_t next;
                do {
                    next = m.load(cpu, head);
                    m.words[node] = next;
                } while (!m.store(cpu, head, node));
            }
        });
    for (auto &w : workers)
        w.join();
    EXPECT_EQ(errors, 0);
    uint32_t count = 0;
    for (uint32_t n = m.words[head]; n && count <= nodes; n = m.words[n])
        count++;
    EXPECT_EQ(count, nodes);
}
