// Host tests for the arena pin table (mem/arena_pins.h): which guest pages a GPU mapping must leave in the linear arena.

#include <mem/arena_pins.h>

#include <gtest/gtest.h>

#include <utility>
#include <vector>

namespace {

using Runs = std::vector<std::pair<uint32_t, uint32_t>>;

Runs unpinned(const mem_pins::ArenaPins &pins, uint32_t addr, uint32_t size) {
    Runs runs;
    pins.for_each_unpinned_run(addr, size, [&](uint32_t a, uint32_t s) { runs.emplace_back(a, s); });
    return runs;
}

} // namespace

TEST(ArenaPins, NothingPinnedIsOneRun) {
    mem_pins::ArenaPins pins;
    EXPECT_EQ(unpinned(pins, 0x80000000u, 0x4000), (Runs{ { 0x80000000u, 0x4000 } }));
}

TEST(ArenaPins, PinnedPagesSplitTheRange) {
    mem_pins::ArenaPins pins;
    pins.add(0x80001800u, 0x1000); // touches the pages 0x80001000 and 0x80002000
    EXPECT_TRUE(pins.contains(0x80001));
    EXPECT_TRUE(pins.contains(0x80002));
    EXPECT_FALSE(pins.contains(0x80003));
    EXPECT_EQ(unpinned(pins, 0x80000000u, 0x5000), (Runs{ { 0x80000000u, 0x1000 }, { 0x80003000u, 0x2000 } }));
}

TEST(ArenaPins, FullyPinnedRangeHasNoRun) {
    mem_pins::ArenaPins pins;
    pins.add(0x80000000u, 0x2000);
    EXPECT_TRUE(unpinned(pins, 0x80000000u, 0x2000).empty());
}

TEST(ArenaPins, ReferencesAreCounted) {
    mem_pins::ArenaPins pins;
    pins.add(0x80000000u, 0x1000);
    pins.add(0x80000000u, 0x1000);
    pins.remove(0x80000000u, 0x1000);
    EXPECT_TRUE(pins.contains(0x80000));
    pins.remove(0x80000000u, 0x1000);
    EXPECT_FALSE(pins.contains(0x80000));
    pins.remove(0x80000000u, 0x1000); // an unbalanced remove is ignored
    EXPECT_FALSE(pins.contains(0x80000));
}

TEST(ArenaPins, FreeingMemoryDropsEveryReference) {
    mem_pins::ArenaPins pins;
    pins.add(0x80000000u, 0x3000);
    pins.add(0x80000000u, 0x3000);
    pins.erase_pages(0x80001, 2);
    EXPECT_TRUE(pins.contains(0x80000));
    EXPECT_FALSE(pins.contains(0x80001));
    EXPECT_FALSE(pins.contains(0x80002));
}

TEST(ArenaPins, RangeEndingAtTheTopOfTheAddressSpace) {
    mem_pins::ArenaPins pins;
    pins.add(0xFFFFF000u, 0x1000);
    EXPECT_TRUE(pins.contains(0xFFFFF));
    EXPECT_EQ(unpinned(pins, 0xFFFFE000u, 0x2000), (Runs{ { 0xFFFFE000u, 0x1000 } }));
}
