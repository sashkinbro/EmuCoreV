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

TEST(ArenaPins, ReadGuestBytesPrefersArenaForPinnedPages) {
    // Pages 0x80000..0x80003 are GPU-mapped (stale 0xAA copy); the page 0x80001 is pinned and holds live bytes in the arena.
    constexpr uint32_t base = 0x80000000u;
    std::vector<uint8_t> arena(0x4000, 0x11);
    std::vector<uint8_t> mapped(0x4000, 0xAA);
    mem_pins::ArenaPins pins;
    pins.add(base + 0x1000, 0x1000);
    std::vector<uint8_t> out(0x4000);
    const auto source = [&](uint32_t address) -> const uint8_t * { return mapped.data() + (address - base); };
    pins.read_guest_bytes(arena.data() - base, base, out.data(), out.size(), source);
    EXPECT_EQ(out[0x0000], 0xAA);
    EXPECT_EQ(out[0x0FFF], 0xAA);
    EXPECT_EQ(out[0x1000], 0x11);
    EXPECT_EQ(out[0x1FFF], 0x11);
    EXPECT_EQ(out[0x2000], 0xAA);
    EXPECT_EQ(out[0x3FFF], 0xAA);
}

TEST(ArenaPins, ReadGuestBytesUnalignedRangeAcrossPinnedPage) {
    constexpr uint32_t base = 0x80000000u;
    std::vector<uint8_t> arena(0x3000, 0x11);
    std::vector<uint8_t> mapped(0x3000, 0xAA);
    mem_pins::ArenaPins pins;
    pins.add(base + 0x1000, 1);
    std::vector<uint8_t> out(0x1100);
    pins.read_guest_bytes(arena.data() - base, base + 0xF80, out.data(), out.size(),
        [&](uint32_t address) -> const uint8_t * { return mapped.data() + (address - base); });
    EXPECT_EQ(out[0x7F], 0xAA);
    EXPECT_EQ(out[0x80], 0x11);
    EXPECT_EQ(out[0x107F], 0x11);
    EXPECT_EQ(out[0x1080], 0xAA);
}
